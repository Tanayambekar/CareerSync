#include "WebJobSearcher.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>
#pragma comment(lib, "winhttp.lib")
#else
#include <cstdio>
#endif

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <iomanip>
#include <map>
#include <sstream>
#include <unordered_set>

namespace {

// ============================================================================
// Lightweight C++14 Recursive-Descent JSON Parser
// ============================================================================
struct JsonVal {
    enum Type { J_NULL, J_BOOL, J_NUMBER, J_STRING, J_ARRAY, J_OBJECT };
    Type type = J_NULL;
    bool boolVal = false;
    double numVal = 0.0;
    std::string strVal;
    std::vector<JsonVal> arrVal;
    std::map<std::string, JsonVal> objVal;

    const JsonVal* get(const std::string& key) const {
        if (type != J_OBJECT) return nullptr;
        auto it = objVal.find(key);
        if (it == objVal.end()) return nullptr;
        return &it->second;
    }

    std::string getStr(const std::string& key, const std::string& def = "") const {
        const JsonVal* v = get(key);
        if (!v) return def;
        if (v->type == J_STRING) return v->strVal;
        if (v->type == J_NUMBER) {
            std::ostringstream os;
            os << v->numVal;
            return os.str();
        }
        return def;
    }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& input) : src(input), pos(0) {}

    bool parse(JsonVal& out) {
        skipWs();
        return parseValue(out);
    }

private:
    const std::string& src;
    size_t pos;

    void skipWs() {
        while (pos < src.size() && (src[pos] == ' ' || src[pos] == '\t' || src[pos] == '\n' || src[pos] == '\r')) {
            ++pos;
        }
    }

    static void appendUtf8(std::string& out, unsigned int cp) {
        if (cp <= 0x7F) {
            out += static_cast<char>(cp);
        } else if (cp <= 0x7FF) {
            out += static_cast<char>(0xC0 | ((cp >> 6) & 0x1F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp <= 0xFFFF) {
            out += static_cast<char>(0xE0 | ((cp >> 12) & 0x0F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | ((cp >> 18) & 0x07));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }

    bool parseString(std::string& out) {
        if (pos >= src.size() || src[pos] != '"') return false;
        ++pos;
        out.clear();
        while (pos < src.size()) {
            char c = src[pos++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos >= src.size()) return false;
                char esc = src[pos++];
                switch (esc) {
                    case '"': out += '"'; break;
                    case '\\': out += '\\'; break;
                    case '/': out += '/'; break;
                    case 'b': out += '\b'; break;
                    case 'f': out += '\f'; break;
                    case 'n': out += '\n'; break;
                    case 'r': out += '\r'; break;
                    case 't': out += '\t'; break;
                    case 'u': {
                        if (pos + 4 > src.size()) return false;
                        unsigned int cp = 0;
                        for (int i = 0; i < 4; ++i) {
                            char h = src[pos++];
                            cp <<= 4;
                            if (h >= '0' && h <= '9') cp |= (h - '0');
                            else if (h >= 'a' && h <= 'f') cp |= (h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') cp |= (h - 'A' + 10);
                            else return false;
                        }
                        if (cp == 0x2019 || cp == 0x2018) out += '\'';
                        else if (cp == 0x201C || cp == 0x201D) out += '"';
                        else if (cp == 0x2013 || cp == 0x2014) out += '-';
                        else if (cp == 0x2022) out += '*';
                        else if (cp == 0x00A0) out += ' ';
                        else appendUtf8(out, cp);
                        break;
                    }
                    default: out += esc; break;
                }
            } else {
                out += c;
            }
        }
        return false;
    }

    bool parseNumber(double& out) {
        size_t start = pos;
        if (pos < src.size() && src[pos] == '-') ++pos;
        while (pos < src.size() && std::isdigit(static_cast<unsigned char>(src[pos]))) ++pos;
        if (pos < src.size() && src[pos] == '.') {
            ++pos;
            while (pos < src.size() && std::isdigit(static_cast<unsigned char>(src[pos]))) ++pos;
        }
        if (pos < src.size() && (src[pos] == 'e' || src[pos] == 'E')) {
            ++pos;
            if (pos < src.size() && (src[pos] == '+' || src[pos] == '-')) ++pos;
            while (pos < src.size() && std::isdigit(static_cast<unsigned char>(src[pos]))) ++pos;
        }
        if (pos == start) return false;
        out = std::atof(src.substr(start, pos - start).c_str());
        return true;
    }

    bool parseArray(JsonVal& out) {
        if (pos >= src.size() || src[pos] != '[') return false;
        ++pos;
        out.type = JsonVal::J_ARRAY;
        skipWs();
        if (pos < src.size() && src[pos] == ']') {
            ++pos;
            return true;
        }
        while (pos < src.size()) {
            skipWs();
            JsonVal item;
            if (!parseValue(item)) return false;
            out.arrVal.push_back(std::move(item));
            skipWs();
            if (pos < src.size() && src[pos] == ',') {
                ++pos;
                continue;
            }
            if (pos < src.size() && src[pos] == ']') {
                ++pos;
                return true;
            }
            return false;
        }
        return false;
    }

    bool parseObject(JsonVal& out) {
        if (pos >= src.size() || src[pos] != '{') return false;
        ++pos;
        out.type = JsonVal::J_OBJECT;
        skipWs();
        if (pos < src.size() && src[pos] == '}') {
            ++pos;
            return true;
        }
        while (pos < src.size()) {
            skipWs();
            std::string key;
            if (!parseString(key)) return false;
            skipWs();
            if (pos >= src.size() || src[pos] != ':') return false;
            ++pos;
            skipWs();
            JsonVal val;
            if (!parseValue(val)) return false;
            out.objVal[key] = std::move(val);
            skipWs();
            if (pos < src.size() && src[pos] == ',') {
                ++pos;
                continue;
            }
            if (pos < src.size() && src[pos] == '}') {
                ++pos;
                return true;
            }
            return false;
        }
        return false;
    }

    bool parseValue(JsonVal& out) {
        skipWs();
        if (pos >= src.size()) return false;
        char c = src[pos];
        if (c == '{') return parseObject(out);
        if (c == '[') return parseArray(out);
        if (c == '"') {
            out.type = JsonVal::J_STRING;
            return parseString(out.strVal);
        }
        if (c == 't' && src.compare(pos, 4, "true") == 0) {
            pos += 4;
            out.type = JsonVal::J_BOOL;
            out.boolVal = true;
            return true;
        }
        if (c == 'f' && src.compare(pos, 5, "false") == 0) {
            pos += 5;
            out.type = JsonVal::J_BOOL;
            out.boolVal = false;
            return true;
        }
        if (c == 'n' && src.compare(pos, 4, "null") == 0) {
            pos += 4;
            out.type = JsonVal::J_NULL;
            return true;
        }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            out.type = JsonVal::J_NUMBER;
            return parseNumber(out.numVal);
        }
        return false;
    }
};

// ============================================================================
// String Helpers
// ============================================================================
std::string toLowerAscii(const std::string& s) {
    std::string r = s;
    std::transform(r.begin(), r.end(), r.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return r;
}

std::string trimAscii(const std::string& s) {
    size_t f = s.find_first_not_of(" \t\r\n");
    if (f == std::string::npos) return "";
    size_t l = s.find_last_not_of(" \t\r\n");
    return s.substr(f, l - f + 1);
}

std::string alnumOnlyLower(const std::string& s) {
    std::string out;
    for (unsigned char c : s) {
        if (std::isalnum(c)) out += static_cast<char>(std::tolower(c));
    }
    return out;
}

std::vector<std::string> tokenizeTitle(const std::string& title) {
    std::string lower = toLowerAscii(title);
    std::vector<std::string> tokens;
    std::string cur;
    for (size_t i = 0; i < lower.size(); ++i) {
        char c = lower[i];
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '+' || c == '#') {
            cur += c;
        } else {
            if (!cur.empty()) {
                tokens.push_back(cur);
                cur.clear();
            }
        }
    }
    if (!cur.empty()) tokens.push_back(cur);

    static const std::unordered_set<std::string> stopWords = {
        "a", "an", "the", "at", "in", "for", "of", "and", "or", "with", "to", "i", "ii", "iii"
    };
    std::vector<std::string> filtered;
    for (const auto& t : tokens) {
        if (stopWords.find(t) == stopWords.end()) {
            filtered.push_back(t);
        }
    }
    return filtered;
}

std::vector<std::string> expandSynonymTokens(const std::string& tok) {
    if (tok == "swe" || tok == "sde") return {"software", "engineer", "developer"};
    if (tok == "cpp") return {"c++", "cpp"};
    if (tok == "c++") return {"c++", "cpp"};
    if (tok == "dev") return {"developer", "engineer"};
    if (tok == "developer") return {"developer", "engineer"};
    if (tok == "engineer") return {"engineer", "developer"};
    if (tok == "ml") return {"machine", "learning"};
    if (tok == "ai") return {"ai", "artificial", "intelligence", "ml"};
    if (tok == "fe" || tok == "frontend") return {"frontend", "front-end", "ui", "web"};
    if (tok == "be" || tok == "backend") return {"backend", "back-end", "server", "systems"};
    if (tok == "fullstack" || tok == "full-stack") return {"fullstack", "full", "stack"};
    if (tok == "qa") return {"qa", "quality", "test", "sdet"};
    if (tok == "devops") return {"devops", "sre", "infrastructure", "platform"};
    if (tok == "intern") return {"intern", "internship", "university", "grad"};
    return {tok};
}

#ifdef _WIN32
std::wstring utf8ToWide(const std::string& str) {
    if (str.empty()) return L"";
    int needed = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), static_cast<int>(str.size()), NULL, 0);
    if (needed <= 0) return L"";
    std::wstring wide(needed, 0);
    MultiByteToWideChar(CP_UTF8, 0, str.c_str(), static_cast<int>(str.size()), &wide[0], needed);
    return wide;
}
#endif

std::string decodeHtmlEntitiesOnce(const std::string& input) {
    std::string out;
    out.reserve(input.size());
    for (size_t i = 0; i < input.size(); ++i) {
        if (input[i] == '&') {
            size_t semi = input.find(';', i + 1);
            if (semi != std::string::npos && semi - i <= 10) {
                std::string ent = input.substr(i + 1, semi - i - 1);
                if (ent == "amp") { out += '&'; i = semi; continue; }
                if (ent == "lt") { out += '<'; i = semi; continue; }
                if (ent == "gt") { out += '>'; i = semi; continue; }
                if (ent == "quot") { out += '"'; i = semi; continue; }
                if (ent == "apos" || ent == "#39") { out += '\''; i = semi; continue; }
                if (ent == "nbsp" || ent == "#160") { out += ' '; i = semi; continue; }
                if (ent == "bull" || ent == "#8226") { out += '-'; i = semi; continue; }
                if (ent == "ndash" || ent == "mdash" || ent == "#8211" || ent == "#8212") { out += '-'; i = semi; continue; }
                if (ent == "rsquo" || ent == "lsquo") { out += '\''; i = semi; continue; }
                if (ent == "rdquo" || ent == "ldquo") { out += '"'; i = semi; continue; }
                if (!ent.empty() && ent[0] == '#') {
                    int code = 0;
                    if (ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X')) {
                        code = static_cast<int>(std::strtol(ent.c_str() + 2, nullptr, 16));
                    } else {
                        code = std::atoi(ent.c_str() + 1);
                    }
                    if (code >= 32 && code <= 126) {
                        out += static_cast<char>(code);
                        i = semi;
                        continue;
                    }
                }
            }
        }
        out += input[i];
    }
    return out;
}

} // namespace

// ============================================================================
// WebJobSearcher Implementation
// ============================================================================
WebJobSearcher::WebJobSearcher() {}

std::string WebJobSearcher::urlEncode(const std::string& value) {
    std::ostringstream escaped;
    escaped.fill('0');
    escaped << std::hex;

    for (unsigned char c : value) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            escaped << c;
        } else if (c == ' ') {
            escaped << "%20";
        } else {
            escaped << std::uppercase;
            escaped << '%' << std::setw(2) << static_cast<int>(c);
            escaped << std::nouppercase;
        }
    }
    return escaped.str();
}

bool WebJobSearcher::httpGet(const std::string& url, std::string& outBody, int& outHttpStatus, std::string& outError, int timeoutMs) {
    outBody.clear();
    outHttpStatus = 0;
    outError.clear();

#ifdef _WIN32
    std::wstring wUrl = utf8ToWide(url);
    if (wUrl.empty()) {
        outError = "Invalid URL";
        return false;
    }

    URL_COMPONENTS urlComp;
    ZeroMemory(&urlComp, sizeof(urlComp));
    urlComp.dwStructSize = sizeof(urlComp);
    urlComp.dwSchemeLength = static_cast<DWORD>(-1);
    urlComp.dwHostNameLength = static_cast<DWORD>(-1);
    urlComp.dwUrlPathLength = static_cast<DWORD>(-1);
    urlComp.dwExtraInfoLength = static_cast<DWORD>(-1);

    if (!WinHttpCrackUrl(wUrl.c_str(), static_cast<DWORD>(wUrl.length()), 0, &urlComp)) {
        outError = "WinHttpCrackUrl failed";
        return false;
    }

    std::wstring host(urlComp.lpszHostName, urlComp.dwHostNameLength);
    std::wstring path;
    if (urlComp.dwUrlPathLength > 0) {
        path.assign(urlComp.lpszUrlPath, urlComp.dwUrlPathLength);
    } else {
        path = L"/";
    }
    if (urlComp.dwExtraInfoLength > 0) {
        path.append(urlComp.lpszExtraInfo, urlComp.dwExtraInfoLength);
    }

    HINTERNET hSession = WinHttpOpen(L"CareerSync-CppWebSearcher/1.0 (Windows; C++14 WinHTTP)",
                                     WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                     WINHTTP_NO_PROXY_NAME,
                                     WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) {
        outError = "WinHttpOpen failed";
        return false;
    }

    WinHttpSetTimeouts(hSession, timeoutMs, timeoutMs, timeoutMs, timeoutMs);

    HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), urlComp.nPort, 0);
    if (!hConnect) {
        outError = "WinHttpConnect failed";
        WinHttpCloseHandle(hSession);
        return false;
    }

    DWORD flags = (urlComp.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", path.c_str(),
                                            NULL, WINHTTP_NO_REFERER,
                                            WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hRequest) {
        outError = "WinHttpOpenRequest failed";
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));

    const wchar_t* headers = L"Accept: application/json, text/html;q=0.9\r\n";
    BOOL sent = WinHttpSendRequest(hRequest, headers, static_cast<DWORD>(-1L),
                                   WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
    if (!sent || !WinHttpReceiveResponse(hRequest, NULL)) {
        DWORD err = GetLastError();
        outError = "Network request failed (WinHTTP error " + std::to_string(err) + ")";
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    DWORD statusCode = 0;
    DWORD statusSize = sizeof(statusCode);
    WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);
    outHttpStatus = static_cast<int>(statusCode);

    const size_t MAX_BYTES = 4 * 1024 * 1024;
    DWORD dwSize = 0;
    while (WinHttpQueryDataAvailable(hRequest, &dwSize) && dwSize > 0) {
        if (outBody.size() >= MAX_BYTES) break;
        std::vector<char> buf(dwSize);
        DWORD dwDownloaded = 0;
        if (WinHttpReadData(hRequest, buf.data(), dwSize, &dwDownloaded) && dwDownloaded > 0) {
            outBody.append(buf.data(), dwDownloaded);
        } else {
            break;
        }
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return true;
#else
    int timeoutSec = std::max(1, (timeoutMs + 999) / 1000);
    std::string safeUrl;
    safeUrl.reserve(url.size());
    for (char c : url) {
        if (c == '\'') safeUrl += "'\\''";
        else if (c != '\n' && c != '\r') safeUrl += c;
    }
    std::string cmd = "curl -sS -L --max-time " + std::to_string(timeoutSec) +
                      " -A 'CareerSync-CppWebSearcher/1.0' -H 'Accept: application/json' "
                      "-w '\\n__HTTP_CODE__%{http_code}' '" + safeUrl + "' 2>/dev/null";
    FILE* pipe = popen(cmd.c_str(), "r");
    if (!pipe) {
        outError = "Failed to invoke curl";
        return false;
    }
    char buf[4096];
    std::string raw;
    const size_t MAX_BYTES = 4 * 1024 * 1024;
    while (std::fgets(buf, sizeof(buf), pipe) != nullptr) {
        if (raw.size() < MAX_BYTES) raw += buf;
    }
    int rc = pclose(pipe);
    size_t marker = raw.rfind("\n__HTTP_CODE__");
    if (marker == std::string::npos) {
        outError = "Network request failed (exit " + std::to_string(rc) + ")";
        return false;
    }
    outHttpStatus = std::atoi(raw.substr(marker + 14).c_str());
    outBody = raw.substr(0, marker);
    if (outHttpStatus == 0) {
        outError = "Network request failed";
        return false;
    }
    return true;
#endif
}

std::string WebJobSearcher::stripHtmlToText(const std::string& html) {
    if (html.empty()) return "";

    std::string decoded = decodeHtmlEntitiesOnce(html);
    if (decoded.find("&lt;") != std::string::npos || decoded.find("&amp;") != std::string::npos) {
        decoded = decodeHtmlEntitiesOnce(decoded);
    }

    std::string out;
    out.reserve(decoded.size());
    bool inTag = false;
    bool inScriptOrStyle = false;
    std::string tagBuf;

    for (size_t i = 0; i < decoded.size(); ++i) {
        char c = decoded[i];
        if (c == '<') {
            inTag = true;
            tagBuf.clear();
            continue;
        }
        if (inTag) {
            if (c == '>') {
                inTag = false;
                std::string tl = toLowerAscii(trimAscii(tagBuf));
                if (tl.rfind("script", 0) == 0 || tl.rfind("style", 0) == 0) {
                    inScriptOrStyle = true;
                } else if (tl.rfind("/script", 0) == 0 || tl.rfind("/style", 0) == 0) {
                    inScriptOrStyle = false;
                } else if (tl.rfind("li", 0) == 0 && (tl.size() == 2 || std::isspace(static_cast<unsigned char>(tl[2])))) {
                    out += "\n- ";
                } else if (tl.rfind("br", 0) == 0 ||
                           tl.rfind("/p", 0) == 0 || tl.rfind("p ", 0) == 0 || tl == "p" ||
                           tl.rfind("/div", 0) == 0 || tl.rfind("/tr", 0) == 0 ||
                           tl.rfind("/h1", 0) == 0 || tl.rfind("/h2", 0) == 0 || tl.rfind("/h3", 0) == 0 ||
                           tl.rfind("/h4", 0) == 0 || tl.rfind("/ul", 0) == 0 || tl.rfind("/ol", 0) == 0) {
                    out += '\n';
                }
            } else {
                if (tagBuf.size() < 64) tagBuf += c;
            }
            continue;
        }

        if (!inScriptOrStyle) {
            out += c;
        }
    }

    out = decodeHtmlEntitiesOnce(out);

    std::stringstream ss(out);
    std::string line;
    std::string cleaned;
    bool prevEmpty = false;
    while (std::getline(ss, line)) {
        std::string t = trimAscii(line);
        if (t.empty()) {
            if (!prevEmpty && !cleaned.empty()) {
                cleaned += '\n';
                prevEmpty = true;
            }
        } else {
            cleaned += t + '\n';
            prevEmpty = false;
        }
    }
    return trimAscii(cleaned);
}

std::vector<std::string> WebJobSearcher::extractRequirementLines(const std::string& cleanText) {
    std::vector<std::string> reqs;
    std::unordered_set<std::string> seen;

    std::stringstream ss(cleanText);
    std::string line;
    bool inRequirementSection = false;

    auto isSectionHeader = [](const std::string& lower) -> int {
        if (lower.size() > 75) return 0;
        if (lower.find("requirement") != std::string::npos ||
            lower.find("qualification") != std::string::npos ||
            lower.find("what you bring") != std::string::npos ||
            lower.find("what you'll need") != std::string::npos ||
            lower.find("what we look for") != std::string::npos ||
            lower.find("who you are") != std::string::npos ||
            lower.find("skills") != std::string::npos ||
            lower.find("must have") != std::string::npos ||
            lower.find("nice to have") != std::string::npos ||
            lower.find("preferred") != std::string::npos ||
            lower.find("your background") != std::string::npos ||
            lower.find("you have") != std::string::npos) {
            return 1;
        }
        if (lower.find("about us") != std::string::npos ||
            lower.find("benefits") != std::string::npos ||
            lower.find("perks") != std::string::npos ||
            lower.find("equal opportunity") != std::string::npos ||
            lower.find("compensation") != std::string::npos) {
            return 2;
        }
        return 0;
    };

    while (std::getline(ss, line)) {
        std::string t = trimAscii(line);
        if (t.size() < 12) continue;

        std::string lower = toLowerAscii(t);
        int hdr = isSectionHeader(lower);
        if (hdr == 1) { inRequirementSection = true; continue; }
        if (hdr == 2) { inRequirementSection = false; continue; }

        bool isBullet = (t[0] == '-' || t[0] == '*');
        std::string body = isBullet ? trimAscii(t.substr(1)) : t;
        if (body.size() < 15 || body.size() > 260) continue;

        bool looksLikeReq = inRequirementSection ||
            lower.find("experience") != std::string::npos ||
            lower.find("proficien") != std::string::npos ||
            lower.find("knowledge of") != std::string::npos ||
            lower.find("familiarity") != std::string::npos ||
            lower.find("bachelor") != std::string::npos ||
            lower.find("degree") != std::string::npos ||
            lower.find("strong ") != std::string::npos ||
            lower.find("years") != std::string::npos ||
            lower.find("ability to") != std::string::npos ||
            lower.find("must ") != std::string::npos ||
            lower.find("required") != std::string::npos;

        if ((isBullet && looksLikeReq) || (inRequirementSection && isBullet)) {
            if (seen.insert(body).second) {
                reqs.push_back(body);
                if (reqs.size() >= 14) break;
            }
        }
    }

    if (reqs.size() < 4) {
        std::stringstream ss2(cleanText);
        while (std::getline(ss2, line)) {
            std::string t = trimAscii(line);
            if (!t.empty() && (t[0] == '-' || t[0] == '*')) {
                std::string body = trimAscii(t.substr(1));
                if (body.size() >= 18 && body.size() <= 240 && seen.insert(body).second) {
                    reqs.push_back(body);
                    if (reqs.size() >= 10) break;
                }
            }
        }
    }
    return reqs;
}

std::vector<std::string> WebJobSearcher::generateCompanySlugs(const std::string& company) const {
    std::vector<std::string> slugs;
    std::unordered_set<std::string> seen;

    auto addSlug = [&](const std::string& s) {
        if (!s.empty() && seen.insert(s).second) {
            slugs.push_back(s);
        }
    };

    std::string lower = toLowerAscii(trimAscii(company));
    std::string alnum = alnumOnlyLower(company);

    if (alnum == "meta" || alnum == "facebook") {
        addSlug("meta");
        addSlug("facebook");
    } else if (alnum == "x" || alnum == "twitter") {
        addSlug("twitter");
        addSlug("x");
    } else if (alnum == "block" || alnum == "square") {
        addSlug("block");
        addSlug("squareup");
    }

    std::string hyphenated;
    for (unsigned char c : lower) {
        if (std::isalnum(c)) hyphenated += static_cast<char>(c);
        else if ((c == ' ' || c == '-' || c == '_') && !hyphenated.empty() && hyphenated.back() != '-') {
            hyphenated += '-';
        }
    }
    if (!hyphenated.empty() && hyphenated.back() == '-') hyphenated.pop_back();

    addSlug(alnum);
    addSlug(hyphenated);

    if (!alnum.empty()) {
        addSlug(alnum + "hq");
        addSlug(alnum + "labs");
    }

    return slugs;
}

bool WebJobSearcher::companyNameMatches(const std::string& queriedCompany, const std::string& candidateCompany) const {
    std::string q = alnumOnlyLower(queriedCompany);
    std::string c = alnumOnlyLower(candidateCompany);
    if (q.empty() || c.empty()) return false;
    if (q == c) return true;
    if (q.size() >= 3 && (c.find(q) != std::string::npos || q.find(c) != std::string::npos)) return true;
    return false;
}

double WebJobSearcher::scoreTitleMatch(const std::string& queriedTitle, const std::string& candidateTitle) const {
    std::string qLower = toLowerAscii(trimAscii(queriedTitle));
    std::string cLower = toLowerAscii(trimAscii(candidateTitle));
    if (qLower.empty() || cLower.empty()) return 0.0;

    if (qLower == cLower) return 1.0;

    std::vector<std::string> qTokens = tokenizeTitle(qLower);
    std::vector<std::string> cTokens = tokenizeTitle(cLower);
    if (qTokens.empty() || cTokens.empty()) return 0.0;

    int matched = 0;
    for (const auto& qt : qTokens) {
        std::vector<std::string> syns = expandSynonymTokens(qt);
        bool tokenHit = false;
        for (const auto& ct : cTokens) {
            for (const auto& syn : syns) {
                if (ct == syn || (syn.size() >= 4 && ct.find(syn) != std::string::npos)) {
                    tokenHit = true;
                    break;
                }
            }
            if (tokenHit) break;
        }
        if (tokenHit) matched++;
    }

    double coverage = static_cast<double>(matched) / static_cast<double>(qTokens.size());
    double bonus = (cLower.find(qLower) != std::string::npos) ? 0.25 : 0.0;

    if (qTokens.size() >= 2 && matched == 0) return 0.0;
    if (qTokens.size() >= 2 && coverage < 0.45 && bonus == 0.0) return coverage * 0.5;

    return std::min(1.0, coverage * 0.8 + bonus);
}

void WebJobSearcher::searchGreenhouse(const std::vector<std::string>& slugs, const std::string& company, const std::string& jobTitle,
                                      std::vector<WebJobPosting>& allCompanyJobs, std::vector<SourceCheckLog>& logs) const {
    size_t maxSlugs = std::min<size_t>(slugs.size(), 3);
    for (size_t idx = 0; idx < maxSlugs; ++idx) {
        const std::string& slug = slugs[idx];
        std::string url = "https://boards-api.greenhouse.io/v1/boards/" + urlEncode(slug) + "/jobs?content=true";
        std::string body, err;
        int status = 0;
        bool ok = httpGet(url, body, status, err, 6000);

        SourceCheckLog log;
        log.sourceName = "Greenhouse (" + slug + ")";
        log.queriedUrl = url;
        log.httpStatus = status;
        log.reachable = ok;

        if (!ok) {
            log.note = err;
            logs.push_back(log);
            return;
        }

        if (status == 200) {
            JsonVal root;
            JsonParser parser(body);
            if (parser.parse(root)) {
                const JsonVal* jobs = root.get("jobs");
                if (jobs && jobs->type == JsonVal::J_ARRAY) {
                    log.totalJobsAtCompany = static_cast<int>(jobs->arrVal.size());
                    log.note = "Board found with " + std::to_string(log.totalJobsAtCompany) + " active postings";
                    logs.push_back(log);

                    for (const auto& j : jobs->arrVal) {
                        WebJobPosting p;
                        p.title = j.getStr("title");
                        p.company = company;
                        p.source = "Greenhouse";
                        p.url = j.getStr("absolute_url");
                        p.postedDate = j.getStr("updated_at");
                        if (p.postedDate.size() >= 10) p.postedDate = p.postedDate.substr(0, 10);

                        const JsonVal* loc = j.get("location");
                        if (loc) p.location = loc->getStr("name");

                        p.rawDescription = j.getStr("content");
                        p.cleanDescription = stripHtmlToText(p.rawDescription);
                        p.titleMatchScore = scoreTitleMatch(jobTitle, p.title);
                        allCompanyJobs.push_back(std::move(p));
                    }
                    return;
                }
            }
        } else {
            log.note = (status == 404) ? "No Greenhouse board for slug '" + slug + "'" : ("HTTP " + std::to_string(status));
        }
        logs.push_back(log);
    }
}

void WebJobSearcher::searchLever(const std::vector<std::string>& slugs, const std::string& company, const std::string& jobTitle,
                                 std::vector<WebJobPosting>& allCompanyJobs, std::vector<SourceCheckLog>& logs) const {
    size_t maxSlugs = std::min<size_t>(slugs.size(), 2);
    for (size_t idx = 0; idx < maxSlugs; ++idx) {
        const std::string& slug = slugs[idx];
        std::string url = "https://api.lever.co/v0/postings/" + urlEncode(slug) + "?mode=json";
        std::string body, err;
        int status = 0;
        bool ok = httpGet(url, body, status, err, 6000);

        SourceCheckLog log;
        log.sourceName = "Lever (" + slug + ")";
        log.queriedUrl = url;
        log.httpStatus = status;
        log.reachable = ok;

        if (!ok) {
            log.note = err;
            logs.push_back(log);
            return;
        }

        if (status == 200) {
            JsonVal root;
            JsonParser parser(body);
            if (parser.parse(root) && root.type == JsonVal::J_ARRAY && !root.arrVal.empty()) {
                log.totalJobsAtCompany = static_cast<int>(root.arrVal.size());
                log.note = "Board found with " + std::to_string(log.totalJobsAtCompany) + " active postings";
                logs.push_back(log);

                for (const auto& j : root.arrVal) {
                    WebJobPosting p;
                    p.title = j.getStr("text");
                    p.company = company;
                    p.source = "Lever";
                    p.url = j.getStr("hostedUrl");

                    const JsonVal* cats = j.get("categories");
                    if (cats) p.location = cats->getStr("location");

                    std::string desc = j.getStr("descriptionPlain");
                    if (desc.empty()) desc = stripHtmlToText(j.getStr("description"));

                    const JsonVal* lists = j.get("lists");
                    if (lists && lists->type == JsonVal::J_ARRAY) {
                        for (const auto& lst : lists->arrVal) {
                            std::string secTitle = lst.getStr("text");
                            std::string secContent = stripHtmlToText(lst.getStr("content"));
                            if (!secTitle.empty()) desc += "\n\n" + secTitle + ":\n";
                            desc += secContent;
                        }
                    }

                    p.rawDescription = desc;
                    p.cleanDescription = trimAscii(desc);
                    p.titleMatchScore = scoreTitleMatch(jobTitle, p.title);
                    allCompanyJobs.push_back(std::move(p));
                }
                return;
            }
            log.note = "0 postings returned";
        } else {
            log.note = (status == 404) ? "No Lever board for slug '" + slug + "'" : ("HTTP " + std::to_string(status));
        }
        logs.push_back(log);
    }
}

void WebJobSearcher::searchAshby(const std::vector<std::string>& slugs, const std::string& company, const std::string& jobTitle,
                                 std::vector<WebJobPosting>& allCompanyJobs, std::vector<SourceCheckLog>& logs) const {
    size_t maxSlugs = std::min<size_t>(slugs.size(), 2);
    for (size_t idx = 0; idx < maxSlugs; ++idx) {
        const std::string& slug = slugs[idx];
        std::string url = "https://api.ashbyhq.com/posting-api/job-board/" + urlEncode(slug);
        std::string body, err;
        int status = 0;
        bool ok = httpGet(url, body, status, err, 6000);

        SourceCheckLog log;
        log.sourceName = "Ashby (" + slug + ")";
        log.queriedUrl = url;
        log.httpStatus = status;
        log.reachable = ok;

        if (!ok) {
            log.note = err;
            logs.push_back(log);
            return;
        }

        if (status == 200) {
            JsonVal root;
            JsonParser parser(body);
            if (parser.parse(root)) {
                const JsonVal* jobs = root.get("jobs");
                if (jobs && jobs->type == JsonVal::J_ARRAY && !jobs->arrVal.empty()) {
                    log.totalJobsAtCompany = static_cast<int>(jobs->arrVal.size());
                    log.note = "Board found with " + std::to_string(log.totalJobsAtCompany) + " active postings";
                    logs.push_back(log);

                    for (const auto& j : jobs->arrVal) {
                        WebJobPosting p;
                        p.title = j.getStr("title");
                        p.company = company;
                        p.source = "Ashby";
                        p.url = j.getStr("jobUrl");
                        p.location = j.getStr("location");
                        p.postedDate = j.getStr("publishedAt");
                        if (p.postedDate.size() >= 10) p.postedDate = p.postedDate.substr(0, 10);

                        std::string plain = j.getStr("descriptionPlain");
                        std::string html = j.getStr("descriptionHtml");
                        p.rawDescription = !html.empty() ? html : plain;
                        p.cleanDescription = !html.empty() ? stripHtmlToText(html) : trimAscii(plain);
                        p.titleMatchScore = scoreTitleMatch(jobTitle, p.title);
                        allCompanyJobs.push_back(std::move(p));
                    }
                    return;
                }
            }
            log.note = "0 postings returned";
        } else {
            log.note = (status == 404) ? "No Ashby board for slug '" + slug + "'" : ("HTTP " + std::to_string(status));
        }
        logs.push_back(log);
    }
}

void WebJobSearcher::searchSmartRecruiters(const std::vector<std::string>& slugs, const std::string& company, const std::string& jobTitle,
                                           std::vector<WebJobPosting>& allCompanyJobs, std::vector<SourceCheckLog>& logs) const {
    if (slugs.empty()) return;
    std::string slug = slugs[0];
    std::string url = "https://api.smartrecruiters.com/v1/companies/" + urlEncode(slug) + "/postings?limit=50";
    std::string body, err;
    int status = 0;
    bool ok = httpGet(url, body, status, err, 6000);

    SourceCheckLog log;
    log.sourceName = "SmartRecruiters (" + slug + ")";
    log.queriedUrl = url;
    log.httpStatus = status;
    log.reachable = ok;

    if (!ok) {
        log.note = err;
        logs.push_back(log);
        return;
    }

    if (status == 200) {
        JsonVal root;
        JsonParser parser(body);
        if (parser.parse(root)) {
            const JsonVal* content = root.get("content");
            if (content && content->type == JsonVal::J_ARRAY && !content->arrVal.empty()) {
                log.totalJobsAtCompany = static_cast<int>(content->arrVal.size());
                log.note = "Board found with " + std::to_string(log.totalJobsAtCompany) + " postings";
                logs.push_back(log);

                std::string bestId;
                double bestScore = -1.0;
                size_t bestIdx = 0;

                for (const auto& j : content->arrVal) {
                    WebJobPosting p;
                    p.title = j.getStr("name");
                    p.company = company;
                    p.source = "SmartRecruiters";
                    std::string id = j.getStr("id");
                    p.url = "https://jobs.smartrecruiters.com/" + slug + "/" + id;
                    p.postedDate = j.getStr("releasedDate");
                    if (p.postedDate.size() >= 10) p.postedDate = p.postedDate.substr(0, 10);

                    const JsonVal* loc = j.get("location");
                    if (loc) {
                        std::string city = loc->getStr("city");
                        std::string country = loc->getStr("country");
                        p.location = city + ((!city.empty() && !country.empty()) ? ", " : "") + country;
                    }
                    p.titleMatchScore = scoreTitleMatch(jobTitle, p.title);
                    if (p.titleMatchScore > bestScore) {
                        bestScore = p.titleMatchScore;
                        bestId = id;
                        bestIdx = allCompanyJobs.size();
                    }
                    allCompanyJobs.push_back(std::move(p));
                }

                if (!bestId.empty() && bestScore >= 0.45) {
                    std::string detailUrl = "https://api.smartrecruiters.com/v1/companies/" + urlEncode(slug) + "/postings/" + urlEncode(bestId);
                    std::string dBody, dErr;
                    int dStatus = 0;
                    if (httpGet(detailUrl, dBody, dStatus, dErr, 6000) && dStatus == 200) {
                        JsonVal dRoot;
                        JsonParser dParser(dBody);
                        if (dParser.parse(dRoot)) {
                            const JsonVal* jobAd = dRoot.get("jobAd");
                            if (jobAd) {
                                const JsonVal* sections = jobAd->get("sections");
                                if (sections) {
                                    std::string combined;
                                    const char* secKeys[] = {"jobDescription", "qualifications", "additionalInformation"};
                                    for (const char* sk : secKeys) {
                                        const JsonVal* sec = sections->get(sk);
                                        if (sec) {
                                            std::string st = sec->getStr("title");
                                            std::string tx = stripHtmlToText(sec->getStr("text"));
                                            if (!tx.empty()) {
                                                if (!st.empty()) combined += st + ":\n";
                                                combined += tx + "\n\n";
                                            }
                                        }
                                    }
                                    allCompanyJobs[bestIdx].rawDescription = combined;
                                    allCompanyJobs[bestIdx].cleanDescription = trimAscii(combined);
                                }
                            }
                            std::string postingUrl = dRoot.getStr("postingUrl");
                            if (!postingUrl.empty()) allCompanyJobs[bestIdx].url = postingUrl;
                        }
                    }
                }
                return;
            }
        }
        log.note = "0 postings returned";
    } else {
        log.note = (status == 404) ? "No SmartRecruiters board" : ("HTTP " + std::to_string(status));
    }
    logs.push_back(log);
}

void WebJobSearcher::searchTheMuse(const std::string& company, const std::string& jobTitle,
                                   std::vector<WebJobPosting>& allCompanyJobs, std::vector<SourceCheckLog>& logs) const {
    std::string url = "https://www.themuse.com/api/public/jobs?company=" + urlEncode(company) + "&page=0";
    std::string body, err;
    int status = 0;
    bool ok = httpGet(url, body, status, err, 6000);

    SourceCheckLog log;
    log.sourceName = "The Muse";
    log.queriedUrl = url;
    log.httpStatus = status;
    log.reachable = ok;

    if (!ok) {
        log.note = err;
        logs.push_back(log);
        return;
    }

    if (status == 200) {
        JsonVal root;
        JsonParser parser(body);
        if (parser.parse(root)) {
            const JsonVal* results = root.get("results");
            if (results && results->type == JsonVal::J_ARRAY) {
                log.totalJobsAtCompany = static_cast<int>(results->arrVal.size());
                log.note = "Found " + std::to_string(log.totalJobsAtCompany) + " company postings";
                logs.push_back(log);

                for (const auto& j : results->arrVal) {
                    std::string compName = company;
                    const JsonVal* co = j.get("company");
                    if (co && !co->getStr("name").empty()) compName = co->getStr("name");
                    if (!companyNameMatches(company, compName)) continue;

                    WebJobPosting p;
                    p.title = j.getStr("name");
                    p.company = compName;
                    p.source = "The Muse";
                    p.postedDate = j.getStr("publication_date");
                    if (p.postedDate.size() >= 10) p.postedDate = p.postedDate.substr(0, 10);

                    const JsonVal* refs = j.get("refs");
                    if (refs) p.url = refs->getStr("landing_page");

                    const JsonVal* locs = j.get("locations");
                    if (locs && locs->type == JsonVal::J_ARRAY && !locs->arrVal.empty()) {
                        p.location = locs->arrVal[0].getStr("name");
                    }

                    p.rawDescription = j.getStr("contents");
                    p.cleanDescription = stripHtmlToText(p.rawDescription);
                    p.titleMatchScore = scoreTitleMatch(jobTitle, p.title);
                    allCompanyJobs.push_back(std::move(p));
                }
                return;
            }
        }
    }
    log.note = "HTTP " + std::to_string(status);
    logs.push_back(log);
}

void WebJobSearcher::searchRemotive(const std::string& company, const std::string& jobTitle,
                                    std::vector<WebJobPosting>& allCompanyJobs, std::vector<SourceCheckLog>& logs) const {
    std::string url = "https://remotive.com/api/remote-jobs?search=" + urlEncode(company);
    std::string body, err;
    int status = 0;
    bool ok = httpGet(url, body, status, err, 6000);

    SourceCheckLog log;
    log.sourceName = "Remotive";
    log.queriedUrl = url;
    log.httpStatus = status;
    log.reachable = ok;

    if (!ok) {
        log.note = err;
        logs.push_back(log);
        return;
    }

    if (status == 200) {
        JsonVal root;
        JsonParser parser(body);
        if (parser.parse(root)) {
            const JsonVal* jobs = root.get("jobs");
            if (jobs && jobs->type == JsonVal::J_ARRAY) {
                int companyHits = 0;
                for (const auto& j : jobs->arrVal) {
                    std::string compName = j.getStr("company_name");
                    if (!companyNameMatches(company, compName)) continue;
                    companyHits++;

                    WebJobPosting p;
                    p.title = j.getStr("title");
                    p.company = compName;
                    p.source = "Remotive";
                    p.url = j.getStr("url");
                    p.location = j.getStr("candidate_required_location", "Remote");
                    p.postedDate = j.getStr("publication_date");
                    if (p.postedDate.size() >= 10) p.postedDate = p.postedDate.substr(0, 10);
                    p.rawDescription = j.getStr("description");
                    p.cleanDescription = stripHtmlToText(p.rawDescription);
                    p.titleMatchScore = scoreTitleMatch(jobTitle, p.title);
                    allCompanyJobs.push_back(std::move(p));
                }
                log.totalJobsAtCompany = companyHits;
                log.note = "Matched " + std::to_string(companyHits) + " postings for company";
                logs.push_back(log);
                return;
            }
        }
    }
    log.note = "HTTP " + std::to_string(status);
    logs.push_back(log);
}

void WebJobSearcher::searchArbeitnow(const std::string& company, const std::string& jobTitle,
                                     std::vector<WebJobPosting>& allCompanyJobs, std::vector<SourceCheckLog>& logs) const {
    std::string url = "https://www.arbeitnow.com/api/job-board-api";
    std::string body, err;
    int status = 0;
    bool ok = httpGet(url, body, status, err, 6000);

    SourceCheckLog log;
    log.sourceName = "Arbeitnow";
    log.queriedUrl = url;
    log.httpStatus = status;
    log.reachable = ok;

    if (!ok) {
        log.note = err;
        logs.push_back(log);
        return;
    }

    if (status == 200) {
        JsonVal root;
        JsonParser parser(body);
        if (parser.parse(root)) {
            const JsonVal* data = root.get("data");
            if (data && data->type == JsonVal::J_ARRAY) {
                int companyHits = 0;
                for (const auto& j : data->arrVal) {
                    std::string compName = j.getStr("company_name");
                    if (!companyNameMatches(company, compName)) continue;
                    companyHits++;

                    WebJobPosting p;
                    p.title = j.getStr("title");
                    p.company = compName;
                    p.source = "Arbeitnow";
                    p.url = j.getStr("url");
                    p.location = j.getStr("location");
                    p.rawDescription = j.getStr("description");
                    p.cleanDescription = stripHtmlToText(p.rawDescription);
                    p.titleMatchScore = scoreTitleMatch(jobTitle, p.title);
                    allCompanyJobs.push_back(std::move(p));
                }
                log.totalJobsAtCompany = companyHits;
                log.note = "Matched " + std::to_string(companyHits) + " postings for company";
                logs.push_back(log);
                return;
            }
        }
    }
    log.note = "HTTP " + std::to_string(status);
    logs.push_back(log);
}

bool WebJobSearcher::locationMatches(const std::string& postingLocation, const std::string& wanted) {
    const std::string loc = toLowerAscii(trimAscii(postingLocation));
    const std::string want = toLowerAscii(trimAscii(wanted));
    if (want.empty()) return true;
    if (loc.empty()) return false;
    if (loc.find(want) != std::string::npos) return true;

    // A country name should also match the main cities listed without the country
    static const std::vector<std::pair<std::string, std::vector<std::string>>> regions = {
        {"india", {"bengaluru", "bangalore", "hyderabad", "pune", "mumbai", "delhi", "gurgaon",
                   "gurugram", "noida", "chennai", "kolkata", "ahmedabad", "kochi", "jaipur"}},
        {"united states", {"usa", "u.s.", "new york", "san francisco", "seattle", "austin", "boston", "chicago"}},
        {"usa", {"united states", "new york", "san francisco", "seattle", "austin", "boston", "chicago"}},
        {"united kingdom", {"uk", "london", "manchester", "edinburgh"}},
        {"uk", {"united kingdom", "london", "manchester", "edinburgh"}},
    };
    for (const auto& r : regions) {
        if (want != r.first) continue;
        for (const auto& city : r.second) {
            if (loc.find(city) != std::string::npos) return true;
        }
    }
    return false;
}

WebJobSearchResult WebJobSearcher::searchJob(const std::string& company,
                                             const std::string& jobTitle,
                                             const SkillDatabase& skillDb,
                                             const std::string& location) const {
    WebJobSearchResult res;
    res.queriedCompany = trimAscii(company);
    res.queriedJobTitle = trimAscii(jobTitle);
    res.queriedLocation = trimAscii(location);

    if (res.queriedCompany.empty() || res.queriedJobTitle.empty()) {
        res.success = false;
        res.affirmed = false;
        res.status = "INVALID_INPUT";
        res.affirmationMessage = "Please enter both a Company Name and a Target Job Title.";
        return res;
    }

    res.success = true;
    std::vector<std::string> slugs = generateCompanySlugs(res.queriedCompany);
    std::vector<WebJobPosting> allCompanyJobs;

    auto hasStrongMatch = [&]() -> bool {
        for (const auto& j : allCompanyJobs) {
            if (j.titleMatchScore >= 0.65) return true;
        }
        return false;
    };

    searchGreenhouse(slugs, res.queriedCompany, res.queriedJobTitle, allCompanyJobs, res.sourceLogs);
    if (!hasStrongMatch()) {
        searchLever(slugs, res.queriedCompany, res.queriedJobTitle, allCompanyJobs, res.sourceLogs);
    }
    if (!hasStrongMatch()) {
        searchAshby(slugs, res.queriedCompany, res.queriedJobTitle, allCompanyJobs, res.sourceLogs);
    }
    if (!hasStrongMatch()) {
        searchSmartRecruiters(slugs, res.queriedCompany, res.queriedJobTitle, allCompanyJobs, res.sourceLogs);
    }

    if (!hasStrongMatch()) {
        searchTheMuse(res.queriedCompany, res.queriedJobTitle, allCompanyJobs, res.sourceLogs);
    }
    if (!hasStrongMatch()) {
        searchRemotive(res.queriedCompany, res.queriedJobTitle, allCompanyJobs, res.sourceLogs);
    }
    if (!hasStrongMatch()) {
        searchArbeitnow(res.queriedCompany, res.queriedJobTitle, allCompanyJobs, res.sourceLogs);
    }

    bool anyReachable = false;
    for (const auto& l : res.sourceLogs) {
        if (l.reachable) { anyReachable = true; break; }
    }

    if (!anyReachable) {
        res.affirmed = false;
        res.status = "NETWORK_ERROR";
        res.affirmationMessage = "Unable to reach live web job APIs from the C++ engine. Please check your internet connection or firewall.";
        return res;
    }

    if (allCompanyJobs.empty()) {
        res.affirmed = false;
        res.status = "NOT_FOUND";
        res.affirmationMessage = "No public job postings were found for '" + res.queriedCompany +
                                 "' across the queried ATS & public job APIs (Greenhouse, Lever, Ashby, SmartRecruiters, The Muse, Remotive, Arbeitnow).";
        return res;
    }

    // Location filter: keep only postings in the requested place
    if (!res.queriedLocation.empty()) {
        const size_t totalBefore = allCompanyJobs.size();
        allCompanyJobs.erase(
            std::remove_if(allCompanyJobs.begin(), allCompanyJobs.end(),
                           [&](const WebJobPosting& p) { return !locationMatches(p.location, res.queriedLocation); }),
            allCompanyJobs.end());
        if (allCompanyJobs.empty()) {
            res.affirmed = false;
            res.status = "COMPANY_FOUND_NO_LOCATION_MATCH";
            res.affirmationMessage = "Company Verified, No Openings in Location: '" + res.queriedCompany + "' has " +
                                     std::to_string(totalBefore) + " active job offer(s) posted online, but none in \"" +
                                     res.queriedLocation + "\".";
            return res;
        }
    }

    std::sort(allCompanyJobs.begin(), allCompanyJobs.end(), [](const WebJobPosting& a, const WebJobPosting& b) {
        return a.titleMatchScore > b.titleMatchScore;
    });

    const double MATCH_THRESHOLD = 0.45;
    if (allCompanyJobs[0].titleMatchScore >= MATCH_THRESHOLD) {
        res.affirmed = true;
        res.status = "FOUND";
        res.bestMatch = allCompanyJobs[0];

        res.bestMatch.requirementLines = extractRequirementLines(res.bestMatch.cleanDescription);

        JobDescription jd;
        jd.loadFromText(res.bestMatch.cleanDescription, res.bestMatch.title, res.bestMatch.company);
        jd.extractRequirements(skillDb);
        res.bestMatch.extractedSkills = jd.getRequirements();

        std::sort(res.bestMatch.extractedSkills.begin(), res.bestMatch.extractedSkills.end(),
                  [](const JobSkillRequirement& a, const JobSkillRequirement& b) {
                      if (a.priority != b.priority) {
                          return static_cast<int>(a.priority) < static_cast<int>(b.priority);
                      }
                      return a.weight > b.weight;
                  });

        res.affirmationMessage = "AFFIRMED: Active job offer retrieved from the web! '" +
                                 res.bestMatch.company + "' currently has an open posting for \"" +
                                 res.bestMatch.title + "\" on " + res.bestMatch.source +
                                 (res.bestMatch.location.empty() ? "" : (" (" + res.bestMatch.location + ")")) + ".";

        for (size_t i = 1; i < allCompanyJobs.size() && res.alternativeMatches.size() < 5; ++i) {
            WebJobPosting alt = allCompanyJobs[i];
            alt.requirementLines = extractRequirementLines(alt.cleanDescription);
            JobDescription altJd;
            altJd.loadFromText(alt.cleanDescription, alt.title, alt.company);
            altJd.extractRequirements(skillDb);
            alt.extractedSkills = altJd.getRequirements();
            res.alternativeMatches.push_back(std::move(alt));
        }
    } else {
        res.affirmed = false;
        res.status = "COMPANY_FOUND_ROLE_NOT_MATCHED";
        res.affirmationMessage = "Company Verified, Role Not Listed: '" + res.queriedCompany +
                                 "' has " + std::to_string(allCompanyJobs.size()) +
                                 " active job offer(s) posted online, but none closely matched \"" +
                                 res.queriedJobTitle + "\". Showing closest open roles at this company.";

        for (size_t i = 0; i < allCompanyJobs.size() && res.alternativeMatches.size() < 6; ++i) {
            WebJobPosting alt = allCompanyJobs[i];
            alt.requirementLines = extractRequirementLines(alt.cleanDescription);
            JobDescription altJd;
            altJd.loadFromText(alt.cleanDescription, alt.title, alt.company);
            altJd.extractRequirements(skillDb);
            alt.extractedSkills = altJd.getRequirements();
            res.alternativeMatches.push_back(std::move(alt));
        }
    }

    return res;
}
