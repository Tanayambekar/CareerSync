#include "HttpServer.h"
#include "ResumeReader.h"
#include "JobDescription.h"
#include <iostream>
#include <sstream>
#include <vector>
#include <iomanip>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <cstdint>

#ifdef _WIN32
#pragma comment(lib, "ws2_32.lib")
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <signal.h>
#endif

static void closeSocketCrossPlatform(SocketType sock) {
#ifdef _WIN32
    closesocket(sock);
#else
    close(sock);
#endif
}

HttpServer::HttpServer(int p) : port(p), serverSocket(INVALID_SOCKET), isRunning(false) {}

HttpServer::~HttpServer() {
    stop();
}

std::string HttpServer::toLowerCopy(const std::string& s) {
    std::string out = s;
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

std::string HttpServer::trimCopy(const std::string& s) {
    size_t first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return "";
    size_t last = s.find_last_not_of(" \t\r\n");
    return s.substr(first, last - first + 1);
}

std::string HttpServer::getHeaderValue(const std::string& headers, const std::string& headerName) {
    std::string lowerHeaders = toLowerCopy(headers);
    std::string needle = toLowerCopy(headerName) + ":";

    size_t pos = 0;
    while (pos < lowerHeaders.size()) {
        size_t lineEnd = lowerHeaders.find("\r\n", pos);
        if (lineEnd == std::string::npos) lineEnd = lowerHeaders.size();

        if (lowerHeaders.compare(pos, needle.size(), needle) == 0) {
            std::string rawVal = headers.substr(pos + needle.size(), lineEnd - (pos + needle.size()));
            return trimCopy(rawVal);
        }

        if (lineEnd == lowerHeaders.size()) break;
        pos = lineEnd + 2;
    }
    return "";
}

std::string HttpServer::urlDecode(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '+') {
            out += ' ';
        } else if (s[i] == '%' && i + 2 < s.size()) {
            char hex[3] = { s[i + 1], s[i + 2], '\0' };
            char* endPtr = nullptr;
            long val = std::strtol(hex, &endPtr, 16);
            if (endPtr == hex + 2) {
                out += static_cast<char>(val);
                i += 2;
            } else {
                out += s[i];
            }
        } else {
            out += s[i];
        }
    }
    return out;
}

std::unordered_map<std::string, FormPart> HttpServer::parseUrlEncodedForm(const std::string& body) {
    std::unordered_map<std::string, FormPart> result;
    size_t pos = 0;
    while (pos < body.size()) {
        size_t amp = body.find('&', pos);
        if (amp == std::string::npos) amp = body.size();
        std::string pair = body.substr(pos, amp - pos);
        size_t eq = pair.find('=');
        if (eq != std::string::npos) {
            std::string key = urlDecode(pair.substr(0, eq));
            std::string val = urlDecode(pair.substr(eq + 1));
            FormPart part;
            part.name = key;
            part.content = val;
            result[key] = part;
        }
        if (amp == body.size()) break;
        pos = amp + 1;
    }
    return result;
}

static std::string extractQuotedParam(const std::string& headerLine, const std::string& key) {
    std::string needle = key + "=\"";
    size_t pos = headerLine.find(needle);
    if (pos == std::string::npos) return "";
    size_t start = pos + needle.size();
    size_t end = headerLine.find('"', start);
    if (end == std::string::npos) return "";
    return headerLine.substr(start, end - start);
}

std::unordered_map<std::string, FormPart> HttpServer::parseMultipartForm(const std::string& body, const std::string& contentType) {
    std::unordered_map<std::string, FormPart> result;

    std::string lowerCt = toLowerCopy(contentType);
    size_t bPos = lowerCt.find("boundary=");
    if (bPos == std::string::npos) return result;

    std::string boundary = contentType.substr(bPos + 9);
    size_t semi = boundary.find(';');
    if (semi != std::string::npos) boundary = boundary.substr(0, semi);
    boundary = trimCopy(boundary);
    if (boundary.size() >= 2 && boundary.front() == '"' && boundary.back() == '"') {
        boundary = boundary.substr(1, boundary.size() - 2);
    }
    if (boundary.empty()) return result;

    std::string delim = "--" + boundary;
    size_t pos = body.find(delim);
    if (pos == std::string::npos) return result;

    while (pos != std::string::npos) {
        pos += delim.size();
        // Closing boundary "--<boundary>--"
        if (pos + 1 < body.size() && body[pos] == '-' && body[pos + 1] == '-') {
            break;
        }
        if (pos + 1 < body.size() && body[pos] == '\r' && body[pos + 1] == '\n') {
            pos += 2;
        } else if (pos < body.size() && body[pos] == '\n') {
            pos += 1;
        }

        size_t nextDelim = body.find("\r\n" + delim, pos);
        bool crlfPrefix = true;
        if (nextDelim == std::string::npos) {
            nextDelim = body.find("\n" + delim, pos);
            crlfPrefix = false;
        }
        if (nextDelim == std::string::npos) {
            nextDelim = body.find(delim, pos);
            crlfPrefix = false;
        }
        if (nextDelim == std::string::npos) break;

        std::string partRaw = body.substr(pos, nextDelim - pos);
        size_t hdrEnd = partRaw.find("\r\n\r\n");
        size_t hdrSepLen = 4;
        if (hdrEnd == std::string::npos) {
            hdrEnd = partRaw.find("\n\n");
            hdrSepLen = 2;
        }

        if (hdrEnd != std::string::npos) {
            std::string partHeaders = partRaw.substr(0, hdrEnd);
            std::string partContent = partRaw.substr(hdrEnd + hdrSepLen);

            std::string disp = getHeaderValue(partHeaders, "Content-Disposition");
            std::string name = extractQuotedParam(disp, "name");
            std::string filename = extractQuotedParam(disp, "filename");

            if (!name.empty()) {
                FormPart fp;
                fp.name = name;
                fp.filename = filename;
                fp.content = partContent;
                result[name] = fp;
            }
        }

        pos = nextDelim + (crlfPrefix ? 2 : 0);
        if (!crlfPrefix && pos < body.size() && body[pos] == '\n') {
            pos += 1;
        }
    }

    return result;
}

std::string HttpServer::sanitizeUploadedText(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (unsigned char c : raw) {
        if (c == '\0') continue;
        if (c == '\r') continue;
        out += static_cast<char>(c);
    }
    return out;
}

std::string HttpServer::escapeHtml(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (char c : s) {
        if (c == '&') out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '"') out += "&quot;";
        else if (c == '\'') out += "&#39;";
        else out += c;
    }
    return out;
}

std::string HttpServer::getSampleResume(const std::string& key) {
    if (key == "web") {
        return "Ananya Verma\n"
               "Email: ananya.v@example.com | New Delhi, India\n"
               "GitHub: github.com/ananya-web\n\n"
               "SUMMARY\n"
               "Motivated Full-Stack Web Developer experienced in modern JavaScript, TypeScript, React, Node.js, and MongoDB.\n\n"
               "TECHNICAL SKILLS\n"
               "- Frontend: JavaScript, TypeScript, React, HTML, CSS\n"
               "- Backend: Node.js, Express.js, REST APIs, JSON\n"
               "- Databases: MongoDB, PostgreSQL, SQLite\n"
               "- Tools & DevOps: Git, GitHub, Docker, Postman, AWS";
    }
    if (key == "data") {
        return "Rohan Iyer\n"
               "Email: rohan.iyer@example.com | Hyderabad, India\n"
               "GitHub: github.com/rohan-data\n\n"
               "SUMMARY\n"
               "Data Analyst & Engineering student with strong command of Python, SQL, and Relational Database Systems.\n\n"
               "TECHNICAL SKILLS\n"
               "- Languages: Python, SQL, C++\n"
               "- Databases: PostgreSQL, MySQL, SQLite, MongoDB\n"
               "- Fundamentals: Database Management Systems (DBMS), Data Structures & Algorithms, Object-Oriented Programming\n"
               "- Tools: Git, Linux, Postman, Docker, REST APIs, JSON";
    }
    if (key == "fresh") {
        return "Aditya Patil\n"
               "Email: aditya.patil@example.com | Pune, India\n"
               "GitHub: github.com/aditya-fresher\n\n"
               "SUMMARY\n"
               "First-year Computer Science undergraduate student with basic foundations in C programming, introductory C++, HTML, and problem-solving concepts.\n\n"
               "TECHNICAL SKILLS\n"
               "- Programming: C, C++ (Basics)\n"
               "- Web: HTML, CSS\n"
               "- Fundamentals: Basic Data Structures, Logic Building\n"
               "- Tools: Git, Windows Command Line";
    }
    // Default: cpp
    return "Aarav Sharma\n"
           "Email: aarav.sharma@example.com | Bengaluru, India\n"
           "GitHub: github.com/aarav-cpp\n\n"
           "SUMMARY\n"
           "Pre-final year Computer Science Engineering student specializing in high-performance systems programming, modern C++ (C++11/C++14), and low-latency algorithms.\n\n"
           "TECHNICAL SKILLS\n"
           "- Programming Languages: C++, C, Python, SQL\n"
           "- Core Fundamentals: Data Structures & Algorithms, Object-Oriented Programming (OOP), Operating Systems, DBMS\n"
           "- Systems & Tools: Linux, Git, GitHub, CMake, Docker, Postman, SQLite\n"
           "- Concepts: Multithreading, Concurrency, Socket Programming, REST APIs\n\n"
           "PROJECTS\n"
           "1. In-Memory Distributed Cache (C++, Linux, Mutex Locks):\n"
           "- High-performance key-value cache engine supporting LRU eviction.\n"
           "- Benchmarked with CMake; handled 40,000+ ops/sec.";
}

std::string HttpServer::getSampleResumeMeta(const std::string& key) {
    if (key == "web") return "Loaded: Ananya Verma (Full-Stack)";
    if (key == "data") return "Loaded: Rohan Iyer (Data Analyst)";
    if (key == "fresh") return "Loaded: Aditya Patil (1st Year CSE)";
    return "Loaded: Aarav Sharma (C++ Systems)";
}

std::string HttpServer::getPredefinedJob(const std::string& key) {
    if (key == "web") {
        return "Job Title: Full-Stack Web Development Intern\n"
               "Company: NovaCloud Digital\n\n"
               "Requirements:\n"
               "- Strong foundations in JavaScript, TypeScript, HTML, and CSS.\n"
               "- Hands-on experience with React and Node.js.\n"
               "- Database knowledge with MongoDB or PostgreSQL.\n"
               "- Experience with REST APIs and Git version control.\n"
               "- Bonus: Docker containerization and AWS exposure.";
    }
    if (key == "data") {
        return "Job Title: Associate Data Analyst & Engineering Intern\n"
               "Company: InsightMetrics Analytics\n\n"
               "Requirements:\n"
               "- Strong command of Python and SQL.\n"
               "- Deep understanding of Database Management Systems (DBMS) and MySQL or PostgreSQL.\n"
               "- Experience working with REST APIs and JSON data pipelines.\n"
               "- Good problem solving skills with Data Structures & Algorithms.\n"
               "- Bonus: Linux shell scripting, Docker, and Git.";
    }
    // Default: cpp
    return "Job Title: Junior C++ Systems & Software Engineer\n"
           "Company: TechNova Systems\n\n"
           "Must-Have Requirements:\n"
           "- Strong knowledge of C++ and Object-Oriented Programming (OOP).\n"
           "- Solid grounding in Data Structures & Algorithms (DSA) and Operating Systems.\n"
           "- Hands-on comfort with Linux command line and Git.\n"
           "- Working knowledge of DBMS and relational databases (SQL).\n\n"
           "Good to Have / Bonus Qualifications:\n"
           "- Experience with Docker containerization.\n"
           "- Knowledge of Qt framework or GUI application development.\n"
           "- Familiarity with CMake build systems.";
}

std::string HttpServer::buildHtmlPage(const std::string& activeSample,
                                      const std::string& activeJobKey,
                                      const std::string& resumeText,
                                      const std::string& resumeMeta,
                                      const MatchResult* result,
                                      const std::string& errorMessage,
                                      const WebSearchPageState& webState) const {
    std::string jobKey = (activeJobKey == "web" || activeJobKey == "data") ? activeJobKey : "cpp";
    std::string metaText = resumeMeta.empty() ? "Custom Resume" : resumeMeta;
    bool useWebMode = (webState.jobSourceMode == "web" && !webState.webJobText.empty());

    std::stringstream html;
    html << "<!DOCTYPE html>\n"
         << "<html lang=\"en\">\n"
         << "<head>\n"
         << "  <meta charset=\"UTF-8\">\n"
         << "  <meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0\">\n"
         << "  <title>CareerSync - Smart Resume-Job Matching &amp; Skill Gap Analysis</title>\n"
         << "  <link rel=\"preconnect\" href=\"https://fonts.googleapis.com\">\n"
         << "  <link rel=\"preconnect\" href=\"https://fonts.gstatic.com\" crossorigin>\n"
         << "  <link href=\"https://fonts.googleapis.com/css2?family=Plus+Jakarta+Sans:wght@400;500;600;700;800&family=JetBrains+Mono:wght@400;600&display=swap\" rel=\"stylesheet\">\n"
         << "  <style>\n"
         << "    :root {\n"
         << "      --primary: #2563eb;\n"
         << "      --primary-hover: #1d4ed8;\n"
         << "      --primary-light: #eff6ff;\n"
         << "      --success: #10b981;\n"
         << "      --success-light: #ecfdf5;\n"
         << "      --danger: #ef4444;\n"
         << "      --danger-light: #fef2f2;\n"
         << "      --warning: #f59e0b;\n"
         << "      --warning-light: #fffbeb;\n"
         << "      --neutral-50: #f8fafc;\n"
         << "      --neutral-100: #f1f5f9;\n"
         << "      --neutral-200: #e2e8f0;\n"
         << "      --neutral-300: #cbd5e1;\n"
         << "      --neutral-600: #475569;\n"
         << "      --neutral-700: #334155;\n"
         << "      --neutral-800: #1e293b;\n"
         << "      --neutral-900: #0f172a;\n"
         << "      --card-bg: #ffffff;\n"
         << "      --shadow-sm: 0 1px 2px 0 rgb(0 0 0 / 0.05);\n"
         << "      --shadow-md: 0 4px 6px -1px rgb(0 0 0 / 0.1), 0 2px 4px -2px rgb(0 0 0 / 0.1);\n"
         << "      --shadow-lg: 0 10px 15px -3px rgb(0 0 0 / 0.1), 0 4px 6px -4px rgb(0 0 0 / 0.1);\n"
         << "    }\n\n"
         << "    * { box-sizing: border-box; margin: 0; padding: 0; }\n"
         << "    body {\n"
         << "      font-family: 'Plus Jakarta Sans', sans-serif;\n"
         << "      background: #f1f5f9;\n"
         << "      color: var(--neutral-800);\n"
         << "      min-height: 100vh;\n"
         << "      display: flex;\n"
         << "      flex-direction: column;\n"
         << "    }\n\n"
         << "    header {\n"
         << "      background: white;\n"
         << "      border-bottom: 1px solid var(--neutral-200);\n"
         << "      padding: 16px 32px;\n"
         << "      display: flex;\n"
         << "      justify-content: space-between;\n"
         << "      align-items: center;\n"
         << "      position: sticky;\n"
         << "      top: 0;\n"
         << "      z-index: 50;\n"
         << "    }\n\n"
         << "    .brand { display: flex; align-items: center; gap: 12px; }\n"
         << "    .brand-icon {\n"
         << "      width: 40px; height: 40px;\n"
         << "      background: linear-gradient(135deg, #2563eb, #4f46e5);\n"
         << "      border-radius: 10px;\n"
         << "      display: flex; align-items: center; justify-content: center;\n"
         << "      color: white; font-weight: 800; font-size: 20px;\n"
         << "      box-shadow: 0 4px 10px rgba(37,99,235,0.3);\n"
         << "    }\n"
         << "    .brand-title { font-size: 20px; font-weight: 800; color: var(--neutral-900); letter-spacing: -0.5px; }\n"
         << "    .brand-tag {\n"
         << "      background: var(--primary-light); color: var(--primary);\n"
         << "      padding: 3px 8px; border-radius: 6px; font-size: 11px; font-weight: 700; text-transform: uppercase;\n"
         << "    }\n\n"
         << "    .server-status {\n"
         << "      display: flex; align-items: center; gap: 8px;\n"
         << "      font-size: 13px; font-weight: 600;\n"
         << "      padding: 6px 14px; border-radius: 20px;\n"
         << "      background: var(--neutral-100); border: 1px solid var(--neutral-200);\n"
         << "      font-family: 'JetBrains Mono', monospace;\n"
         << "    }\n"
         << "    .dot { width: 8px; height: 8px; border-radius: 50%; background: #94a3b8; }\n"
         << "    .dot.online { background: #10b981; box-shadow: 0 0 8px #10b981; }\n\n"
         << "    main { flex: 1; max-width: 1400px; width: 100%; margin: 0 auto; padding: 24px; }\n"
         << "    .grid-main { display: grid; grid-template-columns: 1.1fr 0.9fr; gap: 24px; margin-bottom: 24px; }\n"
         << "    @media (max-width: 980px) { .grid-main { grid-template-columns: 1fr; } }\n\n"
         << "    .panel {\n"
         << "      background: var(--card-bg); border-radius: 16px; padding: 24px;\n"
         << "      box-shadow: var(--shadow-md); border: 1px solid var(--neutral-200);\n"
         << "      display: flex; flex-direction: column;\n"
         << "    }\n"
         << "    .panel-title { font-size: 17px; font-weight: 700; color: var(--neutral-900); display: flex; align-items: center; gap: 8px; margin-bottom: 6px; }\n"
         << "    .panel-subtitle { font-size: 13px; color: var(--neutral-600); margin-bottom: 16px; }\n\n"
         << "    .upload-dropzone {\n"
         << "      display: block;\n"
         << "      border: 2px dashed #93c5fd; background: #f8fafc; border-radius: 14px;\n"
         << "      padding: 20px; text-align: center; cursor: pointer; transition: all 0.2s; margin-bottom: 10px;\n"
         << "    }\n"
         << "    .upload-dropzone:hover { background: var(--primary-light); border-color: var(--primary); }\n"
         << "    .upload-icon { font-size: 30px; margin-bottom: 6px; }\n"
         << "    .upload-text { font-size: 14px; font-weight: 600; color: var(--neutral-800); }\n"
         << "    .upload-subtext { font-size: 12px; color: #64748b; margin-top: 4px; }\n"
         << "    .upload-controls { display: flex; align-items: center; justify-content: space-between; gap: 10px; flex-wrap: wrap; margin-bottom: 16px; }\n"
         << "    .file-input { font-size: 12.5px; color: var(--neutral-700); max-width: 100%; }\n\n"
         << "    .sample-bar { margin-bottom: 16px; }\n"
         << "    .sample-label { font-size: 12px; font-weight: 700; text-transform: uppercase; letter-spacing: 0.5px; color: var(--neutral-600); margin-bottom: 8px; }\n"
         << "    .sample-buttons { display: flex; gap: 8px; flex-wrap: wrap; }\n"
         << "    .btn-sample {\n"
         << "      background: white; border: 1px solid var(--neutral-300); color: var(--neutral-700);\n"
         << "      padding: 8px 14px; border-radius: 10px; font-size: 12.5px; font-weight: 600;\n"
         << "      cursor: pointer; display: inline-flex; align-items: center; gap: 6px; transition: all 0.15s;\n"
         << "      font-family: inherit;\n"
         << "    }\n"
         << "    .btn-sample:hover, .btn-sample.active {\n"
         << "      background: var(--primary); color: white; border-color: var(--primary);\n"
         << "      box-shadow: 0 2px 8px rgba(37,99,235,0.25);\n"
         << "    }\n\n"
         << "    textarea {\n"
         << "      width: 100%; height: 180px; padding: 14px; border-radius: 12px;\n"
         << "      border: 1px solid var(--neutral-300); font-family: inherit; font-size: 13px;\n"
         << "      line-height: 1.5; color: var(--neutral-800); resize: vertical; outline: none; background: #fafafa;\n"
         << "    }\n"
         << "    textarea:focus { border-color: var(--primary); background: white; }\n\n"
         << "    .job-cards { display: flex; flex-direction: column; gap: 12px; }\n"
         << "    .job-card {\n"
         << "      display: block;\n"
         << "      border: 2px solid var(--neutral-200); border-radius: 12px; padding: 16px;\n"
         << "      cursor: pointer; transition: all 0.2s; background: #fafafa; position: relative;\n"
         << "    }\n"
         << "    .job-card input[type=\"radio\"] { position: absolute; opacity: 0; pointer-events: none; }\n"
         << "    .job-card:hover { border-color: #93c5fd; background: white; }\n"
         << "    .job-card:has(input[type=\"radio\"]:checked) {\n"
         << "      border-color: var(--primary); background: #f0f7ff;\n"
         << "      box-shadow: 0 4px 12px rgba(37,99,235,0.12);\n"
         << "    }\n"
         << "    .job-card-header { display: flex; justify-content: space-between; align-items: center; margin-bottom: 6px; }\n"
         << "    .job-card-title { font-size: 15px; font-weight: 700; color: var(--neutral-900); }\n"
         << "    .job-card-company { font-size: 12px; font-weight: 600; color: var(--primary); }\n"
         << "    .lock-pill {\n"
         << "      display: inline-flex; align-items: center; gap: 4px; background: #e2e8f0;\n"
         << "      color: #475569; font-size: 11px; font-weight: 600; padding: 2px 8px; border-radius: 6px;\n"
         << "    }\n"
         << "    .req-list { display: flex; flex-wrap: wrap; gap: 6px; margin-top: 10px; }\n"
         << "    .req-badge { font-size: 11.5px; padding: 3px 8px; border-radius: 6px; font-weight: 600; }\n"
         << "    .req-must { background: #fee2e2; color: #991b1b; border: 1px solid #fecaca; }\n"
         << "    .req-bonus { background: #e0f2fe; color: #0369a1; border: 1px solid #bae6fd; }\n\n"
         << "    .web-search-box { background: #f8fafc; border: 1px solid var(--neutral-200); border-radius: 12px; padding: 16px; margin-bottom: 16px; }\n"
         << "    .web-search-grid { display: grid; grid-template-columns: 1fr 1fr; gap: 10px; margin-bottom: 10px; }\n"
         << "    @media (max-width: 640px) { .web-search-grid { grid-template-columns: 1fr; } }\n"
         << "    .field-label { display: block; font-size: 12px; font-weight: 700; color: var(--neutral-700); margin-bottom: 5px; }\n"
         << "    .text-input { width: 100%; padding: 10px 12px; border-radius: 8px; border: 1px solid var(--neutral-300); font-family: inherit; font-size: 13px; background: white; outline: none; }\n"
         << "    .text-input:focus { border-color: var(--primary); }\n"
         << "    .btn-web-search { width: 100%; background: linear-gradient(135deg, #0f766e, #0d9488); color: white; border: none; padding: 11px 16px; border-radius: 10px; font-family: inherit; font-size: 13.5px; font-weight: 700; cursor: pointer; }\n"
         << "    .btn-web-search:hover { opacity: 0.95; }\n"
         << "    .affirmation-box { border-radius: 10px; padding: 12px 14px; margin-top: 12px; font-size: 13px; line-height: 1.5; }\n"
         << "    .affirmation-box.affirmed { background: #ecfdf5; border: 1px solid #6ee7b7; color: #065f46; }\n"
         << "    .affirmation-box.partial { background: #fffbeb; border: 1px solid #fcd34d; color: #92400e; }\n"
         << "    .affirmation-box.notfound { background: #fef2f2; border: 1px solid #fecaca; color: #991b1b; }\n"
         << "    .retrieved-card { background: white; border: 1px solid var(--neutral-200); border-radius: 10px; padding: 14px; margin-top: 10px; }\n"
         << "    .req-bullets { margin: 8px 0 0 18px; font-size: 12.5px; color: var(--neutral-700); line-height: 1.5; max-height: 180px; overflow-y: auto; }\n"
         << "    .req-bullets li { margin-bottom: 4px; }\n"
         << "    .alt-role-btn { background: #f8fafc; border: 1px solid var(--neutral-300); border-radius: 8px; padding: 6px 10px; font-size: 12px; font-weight: 600; color: var(--neutral-800); cursor: pointer; font-family: inherit; text-align: left; }\n"
         << "    .alt-role-btn:hover { border-color: var(--primary); background: var(--primary-light); color: var(--primary); }\n"
         << "    .source-pill { display: inline-block; font-family: 'JetBrains Mono', monospace; font-size: 11px; padding: 2px 7px; border-radius: 5px; background: #e2e8f0; color: #334155; margin: 2px 4px 2px 0; }\n"
         << "    .mode-switch { display: flex; gap: 14px; align-items: center; margin-bottom: 12px; font-size: 12.5px; font-weight: 700; color: var(--neutral-700); }\n"
         << "    .mode-switch label { display: inline-flex; align-items: center; gap: 6px; cursor: pointer; }\n\n"
         << "    .error-banner {\n"
         << "      background: var(--danger-light); color: #991b1b; border: 1px solid #fecaca;\n"
         << "      border-left: 4px solid var(--danger); padding: 14px 18px; border-radius: 10px;\n"
         << "      margin-bottom: 18px; font-size: 14px; font-weight: 600;\n"
         << "    }\n\n"
         << "    .action-bar { display: flex; justify-content: center; gap: 16px; margin: 12px 0 28px 0; }\n"
         << "    .btn-analyze {\n"
         << "      background: linear-gradient(135deg, #2563eb, #1d4ed8); color: white; border: none;\n"
         << "      padding: 16px 40px; border-radius: 14px; font-size: 16px; font-weight: 700;\n"
         << "      cursor: pointer; display: flex; align-items: center; gap: 10px;\n"
         << "      box-shadow: 0 6px 18px rgba(37,99,235,0.4); transition: all 0.2s; font-family: inherit;\n"
         << "    }\n"
         << "    .btn-analyze:hover { transform: translateY(-2px); box-shadow: 0 8px 24px rgba(37,99,235,0.5); }\n\n"
         << "    #resultsSection { scroll-margin-top: 96px; animation: fadeIn 0.4s ease-out; }\n"
         << "    code { background: rgba(148,163,184,0.18); padding: 2px 6px; border-radius: 4px; font-family: 'JetBrains Mono', monospace; font-size: 12px; }\n"
         << "    @keyframes fadeIn { from { opacity: 0; transform: translateY(10px); } to { opacity: 1; transform: translateY(0); } }\n\n"
         << "    .hero-score-card {\n"
         << "      background: linear-gradient(135deg, #1e293b, #0f172a); color: white;\n"
         << "      border-radius: 20px; padding: 32px; display: flex; align-items: center;\n"
         << "      justify-content: space-between; margin-bottom: 24px; box-shadow: var(--shadow-lg);\n"
         << "    }\n"
         << "    .score-circle {\n"
         << "      width: 130px; height: 130px; border-radius: 50%;\n"
         << "      background: conic-gradient(var(--primary) calc(var(--pct) * 1%), #334155 0);\n"
         << "      display: flex; align-items: center; justify-content: center;\n"
         << "    }\n"
         << "    .score-circle-inner {\n"
         << "      width: 104px; height: 104px; background: #0f172a; border-radius: 50%;\n"
         << "      display: flex; flex-direction: column; align-items: center; justify-content: center;\n"
         << "    }\n"
         << "    .score-number { font-size: 32px; font-weight: 800; color: white; line-height: 1; }\n"
         << "    .score-label { font-size: 11px; text-transform: uppercase; letter-spacing: 0.5px; color: #94a3b8; margin-top: 4px; }\n"
         << "    .hero-info h2 { font-size: 26px; font-weight: 800; margin-bottom: 6px; }\n"
         << "    .hero-info p { color: #94a3b8; font-size: 15px; }\n"
         << "    .fit-status-badge { display: inline-block; margin-top: 10px; padding: 6px 14px; border-radius: 20px; font-weight: 700; font-size: 13px; }\n"
         << "    .fit-high { background: rgba(16,185,129,0.2); color: #34d399; border: 1px solid #059669; }\n"
         << "    .fit-med { background: rgba(245,158,11,0.2); color: #fbbf24; border: 1px solid #d97706; }\n"
         << "    .fit-low { background: rgba(239,68,68,0.2); color: #f87171; border: 1px solid #dc2626; }\n\n"
         << "    .results-grid { display: grid; grid-template-columns: 2fr 1fr; gap: 24px; }\n"
         << "    @media (max-width: 950px) { .results-grid { grid-template-columns: 1fr; } }\n"
         << "    .badges-container { display: flex; flex-wrap: wrap; gap: 8px; margin-top: 12px; }\n"
         << "    .skill-tag { display: inline-flex; align-items: center; gap: 6px; padding: 6px 14px; border-radius: 8px; font-size: 13px; font-weight: 600; }\n"
         << "    .tag-matched { background: var(--success-light); color: #065f46; border: 1px solid #a7f3d0; }\n"
         << "    .tag-gap { background: var(--danger-light); color: #991b1b; border: 1px solid #fecaca; }\n"
         << "    .tag-extra { background: var(--primary-light); color: #1e40af; border: 1px solid #bfdbfe; }\n"
         << "    .advice-card {\n"
         << "      background: #f8fafc; border-left: 4px solid var(--primary); padding: 16px;\n"
         << "      border-radius: 8px; margin-bottom: 12px; font-size: 14px; line-height: 1.5; color: var(--neutral-700);\n"
         << "    }\n"
         << "    .advice-card.critical { border-left-color: var(--danger); background: #fef2f2; }\n"
         << "    .bar-item { margin-bottom: 14px; }\n"
         << "    .bar-label { display: flex; justify-content: space-between; font-size: 13px; font-weight: 600; margin-bottom: 6px; }\n"
         << "    .bar-track { background: var(--neutral-100); height: 8px; border-radius: 4px; overflow: hidden; }\n"
         << "    .bar-progress { height: 100%; background: var(--primary); border-radius: 4px; }\n\n"
         << "    footer {\n"
         << "      background: white; border-top: 1px solid var(--neutral-200); padding: 20px 32px;\n"
         << "      text-align: center; font-size: 13px; color: var(--neutral-600); margin-top: auto;\n"
         << "    }\n"
         << "  </style>\n"
         << "</head>\n"
         << "<body>\n\n"
         << "  <header>\n"
         << "    <div class=\"brand\">\n"
         << "      <div class=\"brand-icon\">CS</div>\n"
         << "      <div>\n"
         << "        <div class=\"brand-title\">CareerSync</div>\n"
         << "        <div style=\"font-size:11px; color:#64748b;\">Smart Resume–Job Matching &amp; Skill Gap Analysis</div>\n"
         << "      </div>\n"
         << "      <span class=\"brand-tag\">v1.0</span>\n"
         << "    </div>\n"
         << "    <div class=\"server-status\">\n"
         << "      <div class=\"dot online\"></div>\n"
#ifdef _WIN32
         << "      <span>C++ Backend Online (Windows &bull; Port " << port << " &bull; " << skillDb.getAllSkills().size() << " Skills)</span>\n"
#else
         << "      <span>C++ Backend Online (macOS &bull; Port " << port << " &bull; " << skillDb.getAllSkills().size() << " Skills)</span>\n"
#endif
         << "    </div>\n"
         << "  </header>\n\n"
         << "  <main>\n"
         << "    <form method=\"POST\" action=\"/analyze\" enctype=\"multipart/form-data\">\n"
         << "      <input type=\"hidden\" name=\"activeSample\" value=\"" << escapeHtml(activeSample) << "\">\n"
         << "      <input type=\"hidden\" name=\"resumeMeta\" value=\"" << escapeHtml(metaText) << "\">\n"
         << "      <input type=\"hidden\" name=\"webJobTitle\" value=\"" << escapeHtml(webState.webJobTitle) << "\">\n"
         << "      <input type=\"hidden\" name=\"webCompany\" value=\"" << escapeHtml(webState.webCompany) << "\">\n"
         << "      <input type=\"hidden\" name=\"webJobText\" value=\"" << escapeHtml(webState.webJobText) << "\">\n\n";

    if (!errorMessage.empty()) {
        html << "      <div class=\"error-banner\">⚠️ " << escapeHtml(errorMessage) << "</div>\n\n";
    }

    html << "      <div class=\"grid-main\">\n"
         << "        <!-- Left: Upload Resume & Samples -->\n"
         << "        <div class=\"panel\">\n"
         << "          <div class=\"panel-title\"><span>📄 Candidate Resume</span></div>\n"
         << "          <div class=\"panel-subtitle\">Upload your resume file, edit text directly, or test with preloaded candidate profiles below.</div>\n\n"
         << "          <label class=\"upload-dropzone\" for=\"resumeFileInput\">\n"
         << "            <div class=\"upload-icon\">📁</div>\n"
         << "            <div class=\"upload-text\">Click to Browse or Drag &amp; Drop Resume File</div>\n"
         << "            <div class=\"upload-subtext\">Supports text-based resumes (.txt, .pdf, .doc)</div>\n"
         << "          </label>\n"
         << "          <div class=\"upload-controls\">\n"
         << "            <input type=\"file\" id=\"resumeFileInput\" name=\"resumeFile\" class=\"file-input\" accept=\".txt,.pdf,.docx,.doc\">\n"
         << "            <button type=\"submit\" name=\"action\" value=\"upload\" class=\"btn-sample\">📤 Load Selected File</button>\n"
         << "          </div>\n\n"
         << "          <div class=\"sample-bar\">\n"
         << "            <div class=\"sample-label\">Or Load a Preloaded Sample Resume:</div>\n"
         << "            <div class=\"sample-buttons\">\n"
         << "              <button type=\"submit\" name=\"sample\" value=\"cpp\" class=\"btn-sample" << (activeSample == "cpp" ? " active" : "") << "\">👨‍💻 1. Aarav (C++ Systems)</button>\n"
         << "              <button type=\"submit\" name=\"sample\" value=\"web\" class=\"btn-sample" << (activeSample == "web" ? " active" : "") << "\">🌐 2. Ananya (Full-Stack)</button>\n"
         << "              <button type=\"submit\" name=\"sample\" value=\"data\" class=\"btn-sample" << (activeSample == "data" ? " active" : "") << "\">📊 3. Rohan (Data Analyst)</button>\n"
         << "              <button type=\"submit\" name=\"sample\" value=\"fresh\" class=\"btn-sample" << (activeSample == "fresh" ? " active" : "") << "\">🐣 4. Aditya (1st Year CSE)</button>\n"
         << "            </div>\n"
         << "          </div>\n\n"
         << "          <div style=\"font-size:12px; font-weight:700; color:#64748b; margin-bottom:6px;\">\n"
         << "            Resume Content Preview (<span>" << escapeHtml(metaText) << "</span>):\n"
         << "          </div>\n"
         << "          <textarea id=\"resumeInput\" name=\"resumeText\" placeholder=\"Uploaded resume text or paste your resume here...\">" << escapeHtml(resumeText) << "</textarea>\n"
         << "        </div>\n\n"
         << "        <!-- Right: Target Job Profile (Live Web Search + Predefined Roles) -->\n"
         << "        <div class=\"panel\">\n"
         << "          <div class=\"panel-title\">\n"
         << "            <span>💼 Target Job Profile</span>\n"
         << "            <span class=\"lock-pill\">🌐 Live C++ Web Search + Presets</span>\n"
         << "          </div>\n"
         << "          <div class=\"panel-subtitle\">Search live company job boards on the web in C++, or select a predefined role below.</div>\n\n"
         << "          <div class=\"web-search-box\">\n"
         << "            <div style=\"font-size:13px; font-weight:800; color:#0f766e; margin-bottom:8px;\">🌐 Search Live Web for Specific Job @ Company (C++)</div>\n"
         << "            <div class=\"web-search-grid\">\n"
         << "              <div>\n"
         << "                <label class=\"field-label\" for=\"companyNameInput\">Specific Company Name</label>\n"
         << "                <input type=\"text\" id=\"companyNameInput\" name=\"companyName\" class=\"text-input\" placeholder=\"e.g. Stripe, Cloudflare, OpenAI\" value=\"" << escapeHtml(webState.queryCompany) << "\">\n"
         << "              </div>\n"
         << "              <div>\n"
         << "                <label class=\"field-label\" for=\"jobTitleInput\">Specific Job Title / Role</label>\n"
         << "                <input type=\"text\" id=\"jobTitleInput\" name=\"jobTitle\" class=\"text-input\" placeholder=\"e.g. Software Engineer, C++ Engineer\" value=\"" << escapeHtml(webState.queryJobTitle) << "\">\n"
         << "              </div>\n"
         << "              <div>\n"
         << "                <label class=\"field-label\" for=\"locationInput\">Location (optional)</label>\n"
         << "                <input type=\"text\" id=\"locationInput\" name=\"location\" class=\"text-input\" placeholder=\"e.g. India, Bengaluru, Remote\" value=\"" << escapeHtml(webState.queryLocation) << "\">\n"
         << "              </div>\n"
         << "            </div>\n"
         << "            <button type=\"submit\" name=\"action\" value=\"websearch\" class=\"btn-web-search\">🔍 Check Web &amp; Retrieve Job Requirements (C++)</button>\n";

    if (webState.searchResult != nullptr) {
        const WebJobSearchResult& sr = *webState.searchResult;
        if (sr.affirmed) {
            html << "            <div class=\"affirmation-box affirmed\">\n"
                 << "              <strong>✅ Affirmation of Retrieval: Job Offer Confirmed on Web</strong><br>\n"
                 << "              " << escapeHtml(sr.affirmationMessage) << "\n"
                 << "            </div>\n"
                 << "            <div class=\"retrieved-card\">\n"
                 << "              <div class=\"job-card-header\">\n"
                 << "                <span class=\"job-card-title\">" << escapeHtml(sr.bestMatch.title) << "</span>\n"
                 << "                <span class=\"job-card-company\">" << escapeHtml(sr.bestMatch.company) << " (" << escapeHtml(sr.bestMatch.source) << ")</span>\n"
                 << "              </div>\n";
            if (!sr.bestMatch.location.empty()) {
                html << "              <div style=\"font-size:12px; color:#64748b;\">Location: " << escapeHtml(sr.bestMatch.location) << "</div>\n";
            }
            if (!sr.bestMatch.url.empty()) {
                html << "              <div style=\"margin:6px 0;\"><a href=\"" << escapeHtml(sr.bestMatch.url) << "\" target=\"_blank\" rel=\"noopener noreferrer\" style=\"font-size:12px; font-weight:700; color:#2563eb;\">🔗 View Official Job Offer on Web ↗</a></div>\n";
            }
            html << "              <div style=\"font-size:12px; font-weight:700; margin-top:8px;\">Skills Needed (" << sr.bestMatch.extractedSkills.size() << "):</div>\n"
                 << "              <div class=\"req-list\" style=\"margin-top:6px;\">\n";
            for (const auto& sk : sr.bestMatch.extractedSkills) {
                bool isMust = (sk.priority == RequirementPriority::MUST_HAVE);
                html << "                <span class=\"req-badge " << (isMust ? "req-must" : "req-bonus") << "\">"
                     << (isMust ? "Must: " : "Bonus: ") << escapeHtml(sk.canonicalName) << "</span>\n";
            }
            html << "              </div>\n"
                 << "              <div style=\"font-size:12px; font-weight:700; margin-top:10px;\">Requirements Extracted:</div>\n";
            if (sr.bestMatch.requirementLines.empty()) {
                html << "              <div style=\"font-size:12px; color:#64748b; margin-top:4px;\">Review full description below.</div>\n";
            } else {
                html << "              <ul class=\"req-bullets\">\n";
                for (const auto& line : sr.bestMatch.requirementLines) {
                    html << "                <li>" << escapeHtml(line) << "</li>\n";
                }
                html << "              </ul>\n";
            }
            html << "              <details style=\"margin-top:8px;\"><summary style=\"font-size:11.5px; font-weight:700; color:#2563eb; cursor:pointer;\">View Full Retrieved Job Description</summary>"
                 << "<pre style=\"white-space:pre-wrap; font-family:inherit; font-size:12px; color:#334155; background:#f8fafc; border:1px solid #e2e8f0; border-radius:8px; padding:10px; margin-top:6px; max-height:200px; overflow-y:auto;\">"
                 << escapeHtml(sr.bestMatch.cleanDescription) << "</pre></details>\n"
                 << "            </div>\n";
        } else {
            bool isPartial = (sr.status == "COMPANY_FOUND_ROLE_NOT_MATCHED");
            html << "            <div class=\"affirmation-box " << (isPartial ? "partial" : "notfound") << "\">\n"
                 << "              <strong>" << (isPartial ? "⚠️ Company Found Online, Exact Role Not Listed" : "❌ Job Offer Not Found") << "</strong><br>\n"
                 << "              " << escapeHtml(sr.affirmationMessage) << "\n"
                 << "            </div>\n";
            if (!sr.alternativeMatches.empty()) {
                html << "            <div class=\"retrieved-card\">\n"
                     << "              <div style=\"font-size:12px; font-weight:700; margin-bottom:6px;\">Open Offers Found at " << escapeHtml(sr.queriedCompany) << " (Click to Select):</div>\n"
                     << "              <div style=\"display:flex; flex-direction:column; gap:6px;\">\n";
                for (size_t i = 0; i < sr.alternativeMatches.size(); ++i) {
                    const auto& alt = sr.alternativeMatches[i];
                    html << "                <input type=\"hidden\" name=\"altTitle_" << i << "\" value=\"" << escapeHtml(alt.title) << "\">\n"
                         << "                <input type=\"hidden\" name=\"altCompany_" << i << "\" value=\"" << escapeHtml(alt.company) << "\">\n"
                         << "                <input type=\"hidden\" name=\"altText_" << i << "\" value=\"" << escapeHtml(alt.cleanDescription) << "\">\n"
                         << "                <button type=\"submit\" name=\"selectWebAlt\" value=\"" << i << "\" class=\"alt-role-btn\">"
                         << escapeHtml(alt.title) << " (" << escapeHtml(alt.source) << ")</button>\n";
                }
                html << "              </div>\n"
                     << "            </div>\n";
            }
        }
        if (!sr.sourceLogs.empty()) {
            html << "            <details style=\"margin-top:8px;\"><summary style=\"font-size:11.5px; font-weight:700; color:#64748b; cursor:pointer;\">Web Sources Checked (" << sr.sourceLogs.size() << ")</summary><div style=\"margin-top:5px;\">\n";
            for (const auto& l : sr.sourceLogs) {
                html << "              <span class=\"source-pill\">" << escapeHtml(l.sourceName) << " &bull; HTTP " << l.httpStatus << "</span>\n";
            }
            html << "            </div></details>\n";
        }
    } else if (!webState.webJobText.empty()) {
        JobDescription webJd;
        webJd.loadFromText(webState.webJobText, webState.webJobTitle, webState.webCompany);
        webJd.extractRequirements(skillDb);
        html << "            <div class=\"affirmation-box affirmed\">\n"
             << "              <strong>✅ Active Web Job Loaded:</strong> " << escapeHtml(webState.webJobTitle) << " @ " << escapeHtml(webState.webCompany) << "\n"
             << "            </div>\n";
    }

    html << "          </div>\n\n"
         << "          <div class=\"mode-switch\">\n"
         << "            <span>Analyze Resume Against:</span>\n"
         << "            <label><input type=\"radio\" name=\"jobSourceMode\" value=\"web\"" << (useWebMode ? " checked" : "") << "> Retrieved Web Job</label>\n"
         << "            <label><input type=\"radio\" name=\"jobSourceMode\" value=\"preset\"" << (!useWebMode ? " checked" : "") << "> Predefined Role Below</label>\n"
         << "          </div>\n\n"
         << "          <div class=\"job-cards\">\n";

    struct JobCardMeta {
        const char* key;
        const char* subtitle;
    };
    const JobCardMeta jobCards[] = {
        {"cpp", "Low-latency systems, memory allocators & infrastructure"},
        {"web", "Modern React frontends, Node.js APIs & cloud services"},
        {"data", "Relational pipelines, business analytics & Python processing"}
    };

    for (size_t i = 0; i < 3; ++i) {
        std::string k = jobCards[i].key;
        JobDescription jd;
        jd.loadFromText(getPredefinedJob(k));
        jd.extractRequirements(skillDb);

        // Sort Must-Have requirements first, then Good-to-Have
        std::vector<JobSkillRequirement> reqs = jd.getRequirements();
        std::stable_sort(reqs.begin(), reqs.end(), [](const JobSkillRequirement& a, const JobSkillRequirement& b) {
            if (a.priority != b.priority) {
                return a.priority == RequirementPriority::MUST_HAVE;
            }
            return a.canonicalName < b.canonicalName;
        });

        html << "            <label class=\"job-card\">\n"
             << "              <input type=\"radio\" name=\"jobKey\" value=\"" << k << "\"" << (jobKey == k ? " checked" : "") << ">\n"
             << "              <div class=\"job-card-header\">\n"
             << "                <span class=\"job-card-title\">" << escapeHtml(jd.getJobTitle()) << "</span>\n"
             << "                <span class=\"job-card-company\">" << escapeHtml(jd.getCompany()) << "</span>\n"
             << "              </div>\n"
             << "              <div style=\"font-size:12px; color:#64748b;\">" << escapeHtml(jobCards[i].subtitle) << "</div>\n"
             << "              <div class=\"req-list\">\n";

        for (const auto& req : reqs) {
            bool isMust = (req.priority == RequirementPriority::MUST_HAVE);
            html << "                <span class=\"req-badge " << (isMust ? "req-must" : "req-bonus") << "\">"
                 << (isMust ? "Must: " : "Bonus: ") << escapeHtml(req.canonicalName) << "</span>\n";
        }

        html << "              </div>\n"
             << "            </label>\n\n";
    }

    html << "          </div>\n"
         << "        </div>\n"
         << "      </div>\n\n"
         << "      <div class=\"action-bar\">\n"
         << "        <button type=\"submit\" name=\"action\" value=\"analyze\" formaction=\"/analyze#resultsSection\" class=\"btn-analyze\">\n"
         << "          <span>⚡ Run C++ Matching &amp; Skill Gap Analysis</span>\n"
         << "        </button>\n"
         << "      </div>\n"
         << "    </form>\n\n";

    if (result != nullptr) {
        int score = static_cast<int>(std::llround(result->weightedMatchPercentage));
        if (score < 0) score = 0;
        if (score > 100) score = 100;

        std::string fitClass = "fit-low";
        if (score >= 75) fitClass = "fit-high";
        else if (score >= 50) fitClass = "fit-med";

        html << "    <div id=\"resultsSection\">\n"
             << "      <div class=\"hero-score-card\">\n"
             << "        <div class=\"hero-info\">\n"
             << "          <h2>" << escapeHtml(result->jobTitle) << " (" << escapeHtml(result->company) << ")</h2>\n"
             << "          <p>Candidate: " << escapeHtml(result->candidateName) << "</p>\n"
             << "          <div class=\"fit-status-badge " << fitClass << "\">" << escapeHtml(result->overallReadinessRating) << "</div>\n"
             << "          <div style=\"font-size:12px; color:#38bdf8; margin-top:8px; font-family:'JetBrains Mono', monospace;\">\n"
#ifdef _WIN32
             << "            🟢 Calculated &amp; Rendered directly by Native C++ Engine (careersync.exe)\n"
#else
             << "            🟢 Calculated &amp; Rendered directly by Native C++ Engine (careersync)\n"
#endif
             << "          </div>\n"
             << "        </div>\n"
             << "        <div class=\"score-circle\" style=\"--pct: " << score << ";\">\n"
             << "          <div class=\"score-circle-inner\">\n"
             << "            <div class=\"score-number\">" << score << "%</div>\n"
             << "            <div class=\"score-label\">Fit Score</div>\n"
             << "          </div>\n"
             << "        </div>\n"
             << "      </div>\n\n"
             << "      <div class=\"results-grid\">\n"
             << "        <div>\n"
             << "          <div class=\"panel\" style=\"margin-bottom: 20px;\">\n"
             << "            <div class=\"panel-title\" style=\"color: #065f46;\">✓ Matched Skills (" << result->matchedSkills.size() << ")</div>\n"
             << "            <p style=\"font-size:13px; color:#64748b; margin-top:4px;\">Skills verified in your resume that meet the target requirements.</p>\n"
             << "            <div class=\"badges-container\">\n";

        if (result->matchedSkills.empty()) {
            html << "              <span style=\"color:#94a3b8; font-size:13px;\">No direct required skill matches detected.</span>\n";
        } else {
            for (const auto& s : result->matchedSkills) {
                html << "              <span class=\"skill-tag tag-matched\">✓ " << escapeHtml(s.canonicalName) << "</span>\n";
            }
        }

        html << "            </div>\n"
             << "          </div>\n\n"
             << "          <div class=\"panel\" style=\"margin-bottom: 20px;\">\n"
             << "            <div class=\"panel-title\" style=\"color: #991b1b;\">✗ Identified Skill Gaps (" << result->missingSkills.size() << ")</div>\n"
             << "            <p style=\"font-size:13px; color:#64748b; margin-top:4px;\">Required qualifications not detected in your resume.</p>\n"
             << "            <div class=\"badges-container\">\n";

        if (result->missingSkills.empty()) {
            html << "              <span style=\"color:#10b981; font-size:13px; font-weight:600;\">Outstanding! All target skills matched!</span>\n";
        } else {
            for (const auto& s : result->missingSkills) {
                std::string prio = (s.priority == RequirementPriority::MUST_HAVE) ? "MUST-HAVE" : "GOOD-TO-HAVE";
                html << "              <span class=\"skill-tag tag-gap\">✗ " << escapeHtml(s.canonicalName) << " [" << prio << "]</span>\n";
            }
        }

        html << "            </div>\n"
             << "          </div>\n\n"
             << "          <div class=\"panel\" style=\"margin-bottom: 20px;\">\n"
             << "            <div class=\"panel-title\" style=\"color: #1e40af;\">★ Additional Candidate Strengths (" << result->extraResumeSkills.size() << ")</div>\n"
             << "            <p style=\"font-size:13px; color:#64748b; margin-top:4px;\">Skills in your resume that provide bonus engineering capability.</p>\n"
             << "            <div class=\"badges-container\">\n";

        if (result->extraResumeSkills.empty()) {
            html << "              <span style=\"color:#94a3b8; font-size:13px;\">No additional distinct skills.</span>\n";
        } else {
            for (const auto& s : result->extraResumeSkills) {
                html << "              <span class=\"skill-tag tag-extra\">+ " << escapeHtml(s) << "</span>\n";
            }
        }

        html << "            </div>\n"
             << "          </div>\n\n"
             << "          <div class=\"panel\">\n"
             << "            <div class=\"panel-title\">💡 Actionable Recommendations</div>\n"
             << "            <div style=\"margin-top:14px;\">\n";

        for (size_t i = 0; i < result->tailoredSuggestions.size(); ++i) {
            bool isCritical = (i == 0 && !result->missingSkills.empty());
            html << "              <div class=\"advice-card" << (isCritical ? " critical" : "") << "\">"
                 << escapeHtml(result->tailoredSuggestions[i]) << "</div>\n";
        }

        html << "            </div>\n"
             << "          </div>\n"
             << "        </div>\n\n"
             << "        <div>\n"
             << "          <div class=\"panel\" style=\"margin-bottom: 24px;\">\n"
             << "            <div class=\"panel-title\">📊 Category Alignment</div>\n"
             << "            <div style=\"margin-top: 16px;\">\n";

        if (result->categoryBreakdown.empty()) {
            html << "              <span style=\"color:#94a3b8; font-size:13px;\">No category breakdown available.</span>\n";
        } else {
            for (const auto& pair : result->categoryBreakdown) {
                int pct = (pair.second.totalCount > 0)
                    ? static_cast<int>(static_cast<double>(pair.second.matchedCount) / pair.second.totalCount * 100.0)
                    : 0;
                html << "              <div class=\"bar-item\">\n"
                     << "                <div class=\"bar-label\">\n"
                     << "                  <span>" << escapeHtml(pair.first) << "</span>\n"
                     << "                  <span>" << pair.second.matchedCount << "/" << pair.second.totalCount << " (" << pct << "%)</span>\n"
                     << "                </div>\n"
                     << "                <div class=\"bar-track\"><div class=\"bar-progress\" style=\"width: " << pct << "%;\"></div></div>\n"
                     << "              </div>\n";
            }
        }

        html << "            </div>\n"
             << "          </div>\n\n"
             << "          <div class=\"panel\" style=\"background:#0f172a; color:white; border-color:#334155;\">\n"
             << "            <div class=\"panel-title\" style=\"color:#38bdf8;\">💻 C++ Backend Control</div>\n"
             << "            <p style=\"font-size:13px; color:#94a3b8; margin: 10px 0 14px 0; line-height: 1.5;\">\n"
             << "              Start or restart the native C++ HTTP server with <code>start_server.bat</code> (Windows) or <code>./start_server.sh</code> (macOS). Backend edits auto-rebuild on launch.\n"
             << "            </p>\n"
             << "            <pre style=\"background:#1e293b; padding:12px; border-radius:8px; font-family:'JetBrains Mono', monospace; font-size:12px; color:#a5f3fc; overflow-x:auto;\"># Windows:\n.\\careersync.exe --server " << port << "\n\n# macOS:\n./careersync --server " << port << "</pre>\n"
             << "          </div>\n"
             << "        </div>\n"
             << "      </div>\n"
             << "    </div>\n";
    }

    html << "  </main>\n\n"
         << "  <footer>\n"
         << "    CareerSync System | Pure C++14 Engine &amp; Native HTTP Server | Designed for CSE PBL (Project-Based Learning)\n"
         << "  </footer>\n"
         << "</body>\n"
         << "</html>\n";

    return html.str();
}

std::string HttpServer::unescapeJsonString(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            char next = s[i + 1];
            if (next == 'n') { out += '\n'; i++; }
            else if (next == 'r') { out += '\r'; i++; }
            else if (next == 't') { out += '\t'; i++; }
            else if (next == '"') { out += '"'; i++; }
            else if (next == '\\') { out += '\\'; i++; }
            else { out += next; i++; }
        } else {
            out += s[i];
        }
    }
    return out;
}

std::string HttpServer::escapeJsonString(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (unsigned char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (c == '\b') out += "\\b";
        else if (c == '\f') out += "\\f";
        else if (c < 0x20) {
            char buf[8];
            std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(c));
            out += buf;
        }
        else out += static_cast<char>(c);
    }
    return out;
}

std::string HttpServer::extractJsonField(const std::string& json, const std::string& field) {
    std::string searchKey = "\"" + field + "\"";
    size_t keyPos = json.find(searchKey);
    if (keyPos == std::string::npos) return "";

    size_t colonPos = json.find(':', keyPos + searchKey.length());
    if (colonPos == std::string::npos) return "";

    size_t quoteStart = json.find('"', colonPos + 1);
    if (quoteStart == std::string::npos) return "";

    size_t quoteEnd = quoteStart + 1;
    while (quoteEnd < json.length()) {
        if (json[quoteEnd] == '\\') {
            quoteEnd += 2;
            continue;
        }
        if (json[quoteEnd] == '"') {
            break;
        }
        quoteEnd++;
    }

    if (quoteEnd >= json.length()) return "";

    std::string val = json.substr(quoteStart + 1, quoteEnd - quoteStart - 1);
    return unescapeJsonString(val);
}

std::string HttpServer::buildWebPostingJson(const WebJobPosting& p) {
    std::stringstream ss;
    ss << "{\n";
    ss << "    \"title\": \"" << escapeJsonString(p.title) << "\",\n";
    ss << "    \"company\": \"" << escapeJsonString(p.company) << "\",\n";
    ss << "    \"location\": \"" << escapeJsonString(p.location) << "\",\n";
    ss << "    \"source\": \"" << escapeJsonString(p.source) << "\",\n";
    ss << "    \"url\": \"" << escapeJsonString(p.url) << "\",\n";
    ss << "    \"postedDate\": \"" << escapeJsonString(p.postedDate) << "\",\n";
    ss << "    \"titleMatchScore\": " << std::fixed << std::setprecision(2) << p.titleMatchScore << ",\n";
    ss << "    \"cleanDescription\": \"" << escapeJsonString(p.cleanDescription) << "\",\n";
    ss << "    \"requirementLines\": [";
    for (size_t i = 0; i < p.requirementLines.size(); ++i) {
        ss << "\"" << escapeJsonString(p.requirementLines[i]) << "\"";
        if (i + 1 < p.requirementLines.size()) ss << ", ";
    }
    ss << "],\n";
    ss << "    \"requiredSkills\": [";
    for (size_t i = 0; i < p.extractedSkills.size(); ++i) {
        const auto& sk = p.extractedSkills[i];
        std::string pStr = (sk.priority == RequirementPriority::MUST_HAVE) ? "MUST-HAVE" :
                           (sk.priority == RequirementPriority::GOOD_TO_HAVE) ? "GOOD-TO-HAVE" : "OPTIONAL";
        std::string catName = skillDb.getCategoryName(skillDb.getCategory(sk.canonicalName));
        ss << "{\"name\":\"" << escapeJsonString(sk.canonicalName) << "\","
           << "\"priority\":\"" << pStr << "\","
           << "\"weight\":" << std::fixed << std::setprecision(2) << sk.weight << ","
           << "\"category\":\"" << escapeJsonString(catName) << "\"}";
        if (i + 1 < p.extractedSkills.size()) ss << ", ";
    }
    ss << "]\n";
    ss << "  }";
    return ss.str();
}

std::string HttpServer::buildAnalysisJsonResponse(const MatchResult& result) {
    std::stringstream ss;
    ss << "{\n";
    ss << "  \"success\": true,\n";
    ss << "  \"engine\": \"C++ Native Core Engine (v1.0)\",\n";
    ss << "  \"candidateName\": \"" << escapeJsonString(result.candidateName) << "\",\n";
    ss << "  \"jobTitle\": \"" << escapeJsonString(result.jobTitle) << "\",\n";
    ss << "  \"company\": \"" << escapeJsonString(result.company) << "\",\n";
    ss << "  \"weightedScore\": " << std::fixed << std::setprecision(1) << result.weightedMatchPercentage << ",\n";
    ss << "  \"simpleScore\": " << std::fixed << std::setprecision(1) << result.simpleMatchPercentage << ",\n";
    ss << "  \"fitStatus\": \"" << escapeJsonString(result.overallReadinessRating) << "\",\n";

    ss << "  \"matchedSkills\": [";
    for (size_t i = 0; i < result.matchedSkills.size(); ++i) {
        const auto& s = result.matchedSkills[i];
        ss << "{\"name\":\"" << escapeJsonString(s.canonicalName) << "\", \"weight\":"
           << s.weight << ", \"category\":\"" << skillDb.getCategoryName(s.category) << "\"}";
        if (i + 1 < result.matchedSkills.size()) ss << ", ";
    }
    ss << "],\n";

    ss << "  \"missingSkills\": [";
    for (size_t i = 0; i < result.missingSkills.size(); ++i) {
        const auto& s = result.missingSkills[i];
        std::string pStr = (s.priority == RequirementPriority::MUST_HAVE) ? "MUST-HAVE" : "GOOD-TO-HAVE";
        ss << "{\"name\":\"" << escapeJsonString(s.canonicalName) << "\", \"weight\":"
           << s.weight << ", \"priority\":\"" << pStr << "\"}";
        if (i + 1 < result.missingSkills.size()) ss << ", ";
    }
    ss << "],\n";

    ss << "  \"extraSkills\": [";
    for (size_t i = 0; i < result.extraResumeSkills.size(); ++i) {
        ss << "\"" << escapeJsonString(result.extraResumeSkills[i]) << "\"";
        if (i + 1 < result.extraResumeSkills.size()) ss << ", ";
    }
    ss << "],\n";

    ss << "  \"categories\": [";
    size_t catIdx = 0;
    for (const auto& pair : result.categoryBreakdown) {
        double pct = (pair.second.totalCount > 0) ?
            (static_cast<double>(pair.second.matchedCount) / pair.second.totalCount * 100.0) : 0.0;
        ss << "{\"name\":\"" << escapeJsonString(pair.first) << "\", \"matched\":"
           << pair.second.matchedCount << ", \"total\":" << pair.second.totalCount
           << ", \"pct\":" << static_cast<int>(pct) << "}";
        if (++catIdx < result.categoryBreakdown.size()) ss << ", ";
    }
    ss << "],\n";

    ss << "  \"recommendations\": [";
    for (size_t i = 0; i < result.tailoredSuggestions.size(); ++i) {
        ss << "\"" << escapeJsonString(result.tailoredSuggestions[i]) << "\"";
        if (i + 1 < result.tailoredSuggestions.size()) ss << ", ";
    }
    ss << "]\n";
    ss << "}";
    return ss.str();
}

static std::string buildHttpResponse(const std::string& status,
                                     const std::string& contentType,
                                     const std::string& body) {
    return "HTTP/1.1 " + status + "\r\n"
           "Content-Type: " + contentType + "\r\n"
           "Access-Control-Allow-Origin: *\r\n"
           "Cache-Control: no-store\r\n"
           "Content-Length: " + std::to_string(body.length()) + "\r\n"
           "Connection: close\r\n\r\n" + body;
}

std::string HttpServer::processRequest(const std::string& requestStr) {
    size_t headEnd = requestStr.find("\r\n\r\n");
    std::string headerBlock = (headEnd != std::string::npos) ? requestStr.substr(0, headEnd) : requestStr;
    std::string body = (headEnd != std::string::npos) ? requestStr.substr(headEnd + 4) : "";

    std::stringstream reqStream(headerBlock);
    std::string method, rawUrl, proto;
    reqStream >> method >> rawUrl >> proto;

    std::string path = rawUrl;
    std::string queryStr;
    size_t qPos = rawUrl.find('?');
    if (qPos != std::string::npos) {
        path = rawUrl.substr(0, qPos);
        queryStr = rawUrl.substr(qPos + 1);
    }

    // Handle CORS preflight
    if (method == "OPTIONS") {
        return "HTTP/1.1 204 No Content\r\n"
               "Access-Control-Allow-Origin: *\r\n"
               "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
               "Access-Control-Allow-Headers: Content-Type\r\n"
               "Connection: close\r\n\r\n";
    }

    if (method == "GET") {
        if (path == "/api/health") {
            std::string healthBody = "{\"status\":\"online\",\"engine\":\"C++14 Native Backend\",\"version\":\"1.0\"}";
            return buildHttpResponse("200 OK", "application/json", healthBody);
        }

        if (path == "/" || path == "/index.html" || path == "/analyze") {
            std::unordered_map<std::string, FormPart> qParams = parseUrlEncodedForm(queryStr);
            std::string sampleKey = "cpp";
            if (qParams.count("sample")) {
                std::string s = qParams["sample"].content;
                if (s == "cpp" || s == "web" || s == "data" || s == "fresh") sampleKey = s;
            }
            std::string jobKey = "cpp";
            if (qParams.count("job")) {
                std::string j = qParams["job"].content;
                if (j == "cpp" || j == "web" || j == "data") jobKey = j;
            }
            std::string html = buildHtmlPage(sampleKey, jobKey, getSampleResume(sampleKey),
                                             getSampleResumeMeta(sampleKey), nullptr, "");
            return buildHttpResponse("200 OK", "text/html; charset=utf-8", html);
        }
    }

    if (method == "POST") {
        if (path == "/api/analyze") {
            std::string resumeText = extractJsonField(body, "resume");
            std::string jobText = extractJsonField(body, "job");
            std::string jobTitle = extractJsonField(body, "jobTitle");
            std::string company = extractJsonField(body, "company");

            ResumeReader resume;
            resume.loadFromText(resumeText);
            resume.extractSkills(skillDb);

            JobDescription job;
            if (!jobTitle.empty() && !company.empty()) {
                job.loadFromText(jobText, jobTitle, company);
            } else {
                job.loadFromText(jobText);
            }
            job.extractRequirements(skillDb);

            MatchResult result = engine.analyze(resume, job, skillDb);
            return buildHttpResponse("200 OK", "application/json", buildAnalysisJsonResponse(result));
        }

        if (path == "/api/search-job") {
            std::string company = extractJsonField(body, "company");
            std::string jobTitle = extractJsonField(body, "jobTitle");
            std::string location = extractJsonField(body, "location");
            std::string resumeText = extractJsonField(body, "resume");

            WebJobSearchResult searchRes = webSearcher.searchJob(company, jobTitle, skillDb, location);

            MatchResult matchRes;
            const MatchResult* matchPtr = nullptr;
            if (searchRes.affirmed && !resumeText.empty()) {
                ResumeReader resume;
                resume.loadFromText(resumeText);
                resume.extractSkills(skillDb);

                JobDescription job;
                job.loadFromText(searchRes.bestMatch.cleanDescription,
                                 searchRes.bestMatch.title,
                                 searchRes.bestMatch.company);
                job.extractRequirements(skillDb);

                matchRes = engine.analyze(resume, job, skillDb);
                matchPtr = &matchRes;
            }

            std::stringstream ss;
            ss << "{\n"
               << "  \"success\": " << (searchRes.success ? "true" : "false") << ",\n"
               << "  \"affirmed\": " << (searchRes.affirmed ? "true" : "false") << ",\n"
               << "  \"status\": \"" << escapeJsonString(searchRes.status) << "\",\n"
               << "  \"affirmationMessage\": \"" << escapeJsonString(searchRes.affirmationMessage) << "\",\n"
               << "  \"queriedCompany\": \"" << escapeJsonString(searchRes.queriedCompany) << "\",\n"
               << "  \"queriedJobTitle\": \"" << escapeJsonString(searchRes.queriedJobTitle) << "\",\n"
               << "  \"matchedJob\": " << (searchRes.affirmed ? buildWebPostingJson(searchRes.bestMatch) : "null") << ",\n"
               << "  \"alternativeMatches\": [";
            for (size_t i = 0; i < searchRes.alternativeMatches.size(); ++i) {
                ss << buildWebPostingJson(searchRes.alternativeMatches[i]);
                if (i + 1 < searchRes.alternativeMatches.size()) ss << ", ";
            }
            ss << "],\n"
               << "  \"sourceLogs\": [";
            for (size_t i = 0; i < searchRes.sourceLogs.size(); ++i) {
                const auto& l = searchRes.sourceLogs[i];
                ss << "{\"sourceName\":\"" << escapeJsonString(l.sourceName) << "\","
                   << "\"httpStatus\":" << l.httpStatus << ","
                   << "\"totalJobsAtCompany\":" << l.totalJobsAtCompany << ","
                   << "\"reachable\":" << (l.reachable ? "true" : "false") << ","
                   << "\"note\":\"" << escapeJsonString(l.note) << "\"}";
                if (i + 1 < searchRes.sourceLogs.size()) ss << ", ";
            }
            ss << "],\n"
               << "  \"matchAnalysis\": " << (matchPtr ? buildAnalysisJsonResponse(*matchPtr) : "null") << "\n"
               << "}";
            return buildHttpResponse("200 OK", "application/json", ss.str());
        }

        if (path == "/" || path == "/index.html" || path == "/analyze") {
            std::string contentType = getHeaderValue(headerBlock, "Content-Type");
            std::string lowerCt = toLowerCopy(contentType);

            std::unordered_map<std::string, FormPart> fields;
            if (lowerCt.find("multipart/form-data") != std::string::npos) {
                fields = parseMultipartForm(body, contentType);
            } else {
                fields = parseUrlEncodedForm(body);
            }

            std::string jobKey = "cpp";
            if (fields.count("jobKey")) {
                std::string j = trimCopy(fields["jobKey"].content);
                if (j == "cpp" || j == "web" || j == "data") jobKey = j;
            }

            std::string activeSample = fields.count("activeSample") ? trimCopy(fields["activeSample"].content) : "";
            std::string resumeMeta = fields.count("resumeMeta") ? trimCopy(fields["resumeMeta"].content) : "Custom Resume";
            std::string resumeText = fields.count("resumeText") ? sanitizeUploadedText(fields["resumeText"].content) : "";

            WebSearchPageState webState;
            webState.queryCompany = fields.count("companyName") ? trimCopy(fields["companyName"].content) : "";
            webState.queryJobTitle = fields.count("jobTitle") ? trimCopy(fields["jobTitle"].content) : "";
            webState.queryLocation = fields.count("location") ? trimCopy(fields["location"].content) : "";
            webState.jobSourceMode = fields.count("jobSourceMode") ? trimCopy(fields["jobSourceMode"].content) : "preset";
            webState.webJobTitle = fields.count("webJobTitle") ? trimCopy(fields["webJobTitle"].content) : "";
            webState.webCompany = fields.count("webCompany") ? trimCopy(fields["webCompany"].content) : "";
            webState.webJobText = fields.count("webJobText") ? sanitizeUploadedText(fields["webJobText"].content) : "";

            std::string requestedSample = fields.count("sample") ? trimCopy(fields["sample"].content) : "";
            std::string selectWebAlt = fields.count("selectWebAlt") ? trimCopy(fields["selectWebAlt"].content) : "";
            std::string action = fields.count("action") ? trimCopy(fields["action"].content) : "analyze";

            // 0a. Live web job search triggered
            if (action == "websearch") {
                if (webState.queryCompany.empty() || webState.queryJobTitle.empty()) {
                    std::string html = buildHtmlPage(activeSample, jobKey, resumeText, resumeMeta, nullptr,
                                                     "Please enter both a Specific Company Name and a Specific Job Title to search the web.",
                                                     webState);
                    return buildHttpResponse("200 OK", "text/html; charset=utf-8", html);
                }
                WebJobSearchResult sr = webSearcher.searchJob(webState.queryCompany, webState.queryJobTitle, skillDb, webState.queryLocation);
                webState.searchResult = &sr;
                if (sr.affirmed) {
                    webState.jobSourceMode = "web";
                    webState.webJobTitle = sr.bestMatch.title;
                    webState.webCompany = sr.bestMatch.company;
                    webState.webJobText = sr.bestMatch.cleanDescription;
                } else {
                    webState.webJobTitle.clear();
                    webState.webCompany.clear();
                    webState.webJobText.clear();
                }
                std::string html = buildHtmlPage(activeSample, jobKey, resumeText, resumeMeta, nullptr, "", webState);
                return buildHttpResponse("200 OK", "text/html; charset=utf-8", html);
            }

            // 0b. Alternative open role clicked from web search results
            if (!selectWebAlt.empty()) {
                std::string tKey = "altTitle_" + selectWebAlt;
                std::string cKey = "altCompany_" + selectWebAlt;
                std::string dKey = "altText_" + selectWebAlt;
                if (fields.count(tKey) && fields.count(dKey)) {
                    webState.jobSourceMode = "web";
                    webState.webJobTitle = trimCopy(fields[tKey].content);
                    webState.webCompany = fields.count(cKey) ? trimCopy(fields[cKey].content) : webState.queryCompany;
                    webState.webJobText = sanitizeUploadedText(fields[dKey].content);
                }
                std::string html = buildHtmlPage(activeSample, jobKey, resumeText, resumeMeta, nullptr, "", webState);
                return buildHttpResponse("200 OK", "text/html; charset=utf-8", html);
            }

            // 1. Sample resume button clicked
            if (!requestedSample.empty()) {
                if (requestedSample != "cpp" && requestedSample != "web" && requestedSample != "data" && requestedSample != "fresh") {
                    requestedSample = "cpp";
                }
                std::string html = buildHtmlPage(requestedSample, jobKey,
                                                 getSampleResume(requestedSample),
                                                 getSampleResumeMeta(requestedSample),
                                                 nullptr, "", webState);
                return buildHttpResponse("200 OK", "text/html; charset=utf-8", html);
            }

            // Check if a file was uploaded in resumeFile
            bool hasUploadedFile = false;
            std::string uploadedFilename;
            std::string uploadedContent;
            if (fields.count("resumeFile")) {
                uploadedFilename = trimCopy(fields["resumeFile"].filename);
                uploadedContent = sanitizeUploadedText(fields["resumeFile"].content);
                if (!uploadedFilename.empty() && !uploadedContent.empty()) {
                    hasUploadedFile = true;
                }
            }

            // 2. "Load Selected File" button clicked
            if (action == "upload") {
                if (!hasUploadedFile) {
                    std::string errMsg = uploadedFilename.empty()
                        ? "Please choose a resume file first before clicking Load Selected File."
                        : "The selected file \"" + uploadedFilename + "\" is empty or unreadable as text.";
                    std::string html = buildHtmlPage(activeSample, jobKey, resumeText, resumeMeta, nullptr, errMsg, webState);
                    return buildHttpResponse("200 OK", "text/html; charset=utf-8", html);
                }

                long kb = static_cast<long>((uploadedContent.size() + 512) / 1024);
                std::string newMeta = "Uploaded File: " + uploadedFilename + " (" + std::to_string(kb) + " KB)";
                std::string html = buildHtmlPage("", jobKey, uploadedContent, newMeta, nullptr, "", webState);
                return buildHttpResponse("200 OK", "text/html; charset=utf-8", html);
            }

            // 3. "Run C++ Matching & Skill Gap Analysis" clicked
            if (hasUploadedFile) {
                resumeText = uploadedContent;
                activeSample.clear();
                long kb = static_cast<long>((uploadedContent.size() + 512) / 1024);
                resumeMeta = "Uploaded File: " + uploadedFilename + " (" + std::to_string(kb) + " KB)";
            } else if (!activeSample.empty() && trimCopy(resumeText) != trimCopy(getSampleResume(activeSample))) {
                activeSample.clear();
                resumeMeta = "Custom Resume Text";
            }

            if (trimCopy(resumeText).empty()) {
                std::string html = buildHtmlPage(activeSample, jobKey, resumeText, resumeMeta, nullptr,
                                                 "Please upload a resume, paste resume text, or select one of the sample resumes!",
                                                 webState);
                return buildHttpResponse("200 OK", "text/html; charset=utf-8", html);
            }

            ResumeReader resume;
            resume.loadFromText(resumeText);
            resume.extractSkills(skillDb);

            JobDescription job;
            if (webState.jobSourceMode == "web" && !webState.webJobText.empty()) {
                job.loadFromText(webState.webJobText, webState.webJobTitle, webState.webCompany);
            } else {
                job.loadFromText(getPredefinedJob(jobKey));
            }
            job.extractRequirements(skillDb);

            MatchResult result = engine.analyze(resume, job, skillDb);
            std::string html = buildHtmlPage(activeSample, jobKey, resumeText, resumeMeta, &result, "", webState);
            return buildHttpResponse("200 OK", "text/html; charset=utf-8", html);
        }
    }

    std::string notFound = "{\"error\":\"Not Found\"}";
    return buildHttpResponse("404 Not Found", "application/json", notFound);
}

void HttpServer::handleClient(SocketType clientSocket) {
    const size_t maxRequestBytes = 10 * 1024 * 1024; // 10 MB guard
    std::string request;
    char buffer[4096];

    size_t headEnd = std::string::npos;
    while ((headEnd = request.find("\r\n\r\n")) == std::string::npos) {
        int bytesRead = recv(clientSocket, buffer, sizeof(buffer), 0);
        if (bytesRead <= 0) break;
        request.append(buffer, bytesRead);
        if (request.size() >= maxRequestBytes) break;
    }

    if (request.empty()) {
        closeSocketCrossPlatform(clientSocket);
        return;
    }

    if (headEnd != std::string::npos) {
        std::string headers = request.substr(0, headEnd);
        std::string clStr = getHeaderValue(headers, "Content-Length");
        if (!clStr.empty()) {
            long long cl = std::atoll(clStr.c_str());
            if (cl > 0 && static_cast<size_t>(cl) <= maxRequestBytes) {
                size_t totalNeeded = headEnd + 4 + static_cast<size_t>(cl);
                while (request.size() < totalNeeded) {
                    int more = recv(clientSocket, buffer, sizeof(buffer), 0);
                    if (more <= 0) break;
                    request.append(buffer, more);
                }
            }
        }
    }

    std::string response = processRequest(request);
    size_t totalSent = 0;
    while (totalSent < response.size()) {
        int sent = send(clientSocket, response.c_str() + totalSent,
                        static_cast<int>(response.size() - totalSent), 0);
        if (sent <= 0) break;
        totalSent += static_cast<size_t>(sent);
    }

    closeSocketCrossPlatform(clientSocket);
}

bool HttpServer::start() {
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        std::cerr << "[-] WSAStartup failed.\n";
        return false;
    }
#else
    signal(SIGPIPE, SIG_IGN);
#endif

    serverSocket = socket(AF_INET, SOCK_STREAM, 0);
    if (serverSocket == INVALID_SOCKET) {
        std::cerr << "[-] Socket creation failed.\n";
#ifdef _WIN32
        WSACleanup();
#endif
        return false;
    }

    int opt = 1;
#ifdef _WIN32
    setsockopt(serverSocket, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));
#else
    setsockopt(serverSocket, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
#endif

    sockaddr_in serverAddr;
    std::memset(&serverAddr, 0, sizeof(serverAddr));
    serverAddr.sin_family = AF_INET;
    serverAddr.sin_addr.s_addr = INADDR_ANY;
    serverAddr.sin_port = htons(static_cast<uint16_t>(port));

    if (bind(serverSocket, reinterpret_cast<struct sockaddr*>(&serverAddr), sizeof(serverAddr)) == SOCKET_ERROR) {
        std::cerr << "[-] Bind failed on port " << port << ".\n";
        closeSocketCrossPlatform(serverSocket);
        serverSocket = INVALID_SOCKET;
#ifdef _WIN32
        WSACleanup();
#endif
        return false;
    }

    if (listen(serverSocket, 10) == SOCKET_ERROR) {
        std::cerr << "[-] Listen failed.\n";
        closeSocketCrossPlatform(serverSocket);
        serverSocket = INVALID_SOCKET;
#ifdef _WIN32
        WSACleanup();
#endif
        return false;
    }

    isRunning = true;
    std::cout << "\n======================================================\n";
    std::cout << "  CAREERSYNC PURE C++ WEB SERVER ONLINE!\n";
    std::cout << "  Running at: http://localhost:" << port << "/\n";
    std::cout << "  Web Form Endpoint: POST http://localhost:" << port << "/analyze\n";
    std::cout << "======================================================\n";
    std::cout << "Press Ctrl+C in this console to stop the server.\n\n";

    while (isRunning) {
        SocketType client = accept(serverSocket, NULL, NULL);
        if (client != INVALID_SOCKET) {
            handleClient(client);
        }
    }

    return true;
}

void HttpServer::stop() {
    if (isRunning) {
        isRunning = false;
        if (serverSocket != INVALID_SOCKET) {
            closeSocketCrossPlatform(serverSocket);
            serverSocket = INVALID_SOCKET;
        }
#ifdef _WIN32
        WSACleanup();
#endif
    }
}
