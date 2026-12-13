#include "HttpServer.h"
#include "ResumeReader.h"
#include "JobDescription.h"
#include <iostream>
#include <fstream>
#include <sstream>
#include <vector>
#include <iomanip>
#include <algorithm>

#pragma comment(lib, "ws2_32.lib")

HttpServer::HttpServer(int p) : port(p), serverSocket(INVALID_SOCKET), isRunning(false) {}

HttpServer::~HttpServer() {
    stop();
}

std::string HttpServer::loadFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) return "";
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

std::string HttpServer::unescapeJsonString(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            char next = s[i+1];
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
    for (char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else out += c;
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
        if (json[quoteEnd] == '"' && json[quoteEnd - 1] != '\\') {
            break;
        }
        quoteEnd++;
    }

    if (quoteEnd >= json.length()) return "";

    std::string val = json.substr(quoteStart + 1, quoteEnd - quoteStart - 1);
    return unescapeJsonString(val);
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

    // Matched skills
    ss << "  \"matchedSkills\": [";
    for (size_t i = 0; i < result.matchedSkills.size(); ++i) {
        const auto& s = result.matchedSkills[i];
        ss << "{\"name\":\"" << escapeJsonString(s.canonicalName) << "\", \"weight\":" 
           << s.weight << ", \"category\":\"" << skillDb.getCategoryName(s.category) << "\"}";
        if (i + 1 < result.matchedSkills.size()) ss << ", ";
    }
    ss << "],\n";

    // Missing skills (gaps)
    ss << "  \"missingSkills\": [";
    for (size_t i = 0; i < result.missingSkills.size(); ++i) {
        const auto& s = result.missingSkills[i];
        std::string pStr = (s.priority == RequirementPriority::MUST_HAVE) ? "MUST-HAVE" : "GOOD-TO-HAVE";
        ss << "{\"name\":\"" << escapeJsonString(s.canonicalName) << "\", \"weight\":" 
           << s.weight << ", \"priority\":\"" << pStr << "\"}";
        if (i + 1 < result.missingSkills.size()) ss << ", ";
    }
    ss << "],\n";

    // Extra skills
    ss << "  \"extraSkills\": [";
    for (size_t i = 0; i < result.extraResumeSkills.size(); ++i) {
        ss << "\"" << escapeJsonString(result.extraResumeSkills[i]) << "\"";
        if (i + 1 < result.extraResumeSkills.size()) ss << ", ";
    }
    ss << "],\n";

    // Category breakdown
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

    // Recommendations
    ss << "  \"recommendations\": [";
    for (size_t i = 0; i < result.tailoredSuggestions.size(); ++i) {
        ss << "\"" << escapeJsonString(result.tailoredSuggestions[i]) << "\"";
        if (i + 1 < result.tailoredSuggestions.size()) ss << ", ";
    }
    ss << "]\n";
    ss << "}";
    return ss.str();
}

std::string HttpServer::processRequest(const std::string& requestStr) {
    std::stringstream reqStream(requestStr);
    std::string method, url, proto;
    reqStream >> method >> url >> proto;

    // Handle CORS preflight
    if (method == "OPTIONS") {
        return "HTTP/1.1 204 No Content\r\n"
               "Access-Control-Allow-Origin: *\r\n"
               "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
               "Access-Control-Allow-Headers: Content-Type\r\n"
               "Connection: close\r\n\r\n";
    }

    if (method == "GET") {
        if (url == "/api/health") {
            std::string body = "{\"status\":\"online\",\"engine\":\"C++14 Native Backend\",\"version\":\"1.0\"}";
            return "HTTP/1.1 200 OK\r\n"
                   "Content-Type: application/json\r\n"
                   "Access-Control-Allow-Origin: *\r\n"
                   "Content-Length: " + std::to_string(body.length()) + "\r\n"
                   "Connection: close\r\n\r\n" + body;
        }

        // Serve index.html
        if (url == "/" || url == "/index.html") {
            std::string content = loadFile("index.html");
            if (content.empty()) content = "<h1>CareerSync C++ Server</h1><p>index.html not found.</p>";
            return "HTTP/1.1 200 OK\r\n"
                   "Content-Type: text/html\r\n"
                   "Content-Length: " + std::to_string(content.length()) + "\r\n"
                   "Connection: close\r\n\r\n" + content;
        }
    }

    if (method == "POST" && url == "/api/analyze") {
        size_t bodyPos = requestStr.find("\r\n\r\n");
        std::string body = (bodyPos != std::string::npos) ? requestStr.substr(bodyPos + 4) : "";

        std::string resumeText = extractJsonField(body, "resume");
        std::string jobText = extractJsonField(body, "job");

        ResumeReader resume;
        resume.loadFromText(resumeText);
        resume.extractSkills(skillDb);

        JobDescription job;
        job.loadFromText(jobText);
        job.extractRequirements(skillDb);

        MatchResult result = engine.analyze(resume, job, skillDb);
        std::string jsonResponse = buildAnalysisJsonResponse(result);

        return "HTTP/1.1 200 OK\r\n"
               "Content-Type: application/json\r\n"
               "Access-Control-Allow-Origin: *\r\n"
               "Content-Length: " + std::to_string(jsonResponse.length()) + "\r\n"
               "Connection: close\r\n\r\n" + jsonResponse;
    }

    std::string notFound = "{\"error\":\"Not Found\"}";
    return "HTTP/1.1 404 Not Found\r\n"
           "Content-Type: application/json\r\n"
           "Access-Control-Allow-Origin: *\r\n"
           "Content-Length: " + std::to_string(notFound.length()) + "\r\n"
           "Connection: close\r\n\r\n" + notFound;
}

void HttpServer::handleClient(SOCKET clientSocket) {
    std::string request;
    char buffer[4096];
    int bytesRead = recv(clientSocket, buffer, sizeof(buffer) - 1, 0);
    if (bytesRead > 0) {
        buffer[bytesRead] = '\0';
        request.append(buffer, bytesRead);

        // Check for Content-Length to read remaining POST body if needed
        size_t clPos = request.find("Content-Length: ");
        if (clPos != std::string::npos) {
            size_t endCl = request.find("\r\n", clPos);
            int cl = std::atoi(request.substr(clPos + 16, endCl - clPos - 16).c_str());
            size_t headEnd = request.find("\r\n\r\n");
            if (headEnd != std::string::npos) {
                int bodyAlready = request.length() - (headEnd + 4);
                while (bodyAlready < cl) {
                    int more = recv(clientSocket, buffer, sizeof(buffer) - 1, 0);
                    if (more <= 0) break;
                    buffer[more] = '\0';
                    request.append(buffer, more);
                    bodyAlready += more;
                }
            }
        }

        std::string response = processRequest(request);
        send(clientSocket, response.c_str(), response.length(), 0);
    }
    closesocket(clientSocket);
}

bool HttpServer::start() {
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        std::cerr << "[-] WSAStartup failed.\n";
        return false;
    }

    serverSocket = socket(AF_INET, SOCK_STREAM, 0);
    if (serverSocket == INVALID_SOCKET) {
        std::cerr << "[-] Socket creation failed.\n";
        WSACleanup();
        return false;
    }

    sockaddr_in serverAddr;
    serverAddr.sin_family = AF_INET;
    serverAddr.sin_addr.s_addr = INADDR_ANY;
    serverAddr.sin_port = htons(port);

    if (bind(serverSocket, (struct sockaddr*)&serverAddr, sizeof(serverAddr)) == SOCKET_ERROR) {
        std::cerr << "[-] Bind failed on port " << port << ".\n";
        closesocket(serverSocket);
        WSACleanup();
        return false;
    }

    if (listen(serverSocket, 10) == SOCKET_ERROR) {
        std::cerr << "[-] Listen failed.\n";
        closesocket(serverSocket);
        WSACleanup();
        return false;
    }

    isRunning = true;
    std::cout << "\n======================================================\n";
    std::cout << "  CAREERSYNC C++ BACKEND WEB SERVER ONLINE!\n";
    std::cout << "  Running at: http://localhost:" << port << "/\n";
    std::cout << "  API Endpoint: POST http://localhost:" << port << "/api/analyze\n";
    std::cout << "======================================================\n";
    std::cout << "Press Ctrl+C in this console to stop the server.\n\n";

    while (isRunning) {
        SOCKET client = accept(serverSocket, NULL, NULL);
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
            closesocket(serverSocket);
            serverSocket = INVALID_SOCKET;
        }
        WSACleanup();
    }
}
