#ifndef HTTP_SERVER_H
#define HTTP_SERVER_H

#include <string>
#include <unordered_map>

#ifdef _WIN32
#include <winsock2.h>
using SocketType = SOCKET;
#else
using SocketType = int;
#ifndef INVALID_SOCKET
#define INVALID_SOCKET (-1)
#endif
#ifndef SOCKET_ERROR
#define SOCKET_ERROR (-1)
#endif
#endif

#include "SkillDatabase.h"
#include "MatchingEngine.h"
#include "WebJobSearcher.h"

struct FormPart {
    std::string name;
    std::string filename;
    std::string content;
};

struct WebSearchPageState {
    std::string queryCompany;
    std::string queryJobTitle;
    std::string queryLocation;
    std::string jobSourceMode = "preset"; // "web" or "preset"
    std::string webJobTitle;
    std::string webCompany;
    std::string webJobText;
    const WebJobSearchResult* searchResult = nullptr;
};

class HttpServer {
public:
    HttpServer(int port = 8080);
    ~HttpServer();
    
    bool start();
    void stop();

private:
    int port;
    SocketType serverSocket;
    bool isRunning;
    
    SkillDatabase skillDb;
    MatchingEngine engine;
    WebJobSearcher webSearcher;

    void handleClient(SocketType clientSocket);
    std::string processRequest(const std::string& requestStr);
    
    // HTTP & Form parsing helpers in C++
    static std::string toLowerCopy(const std::string& s);
    static std::string trimCopy(const std::string& s);
    static std::string getHeaderValue(const std::string& headers, const std::string& headerName);
    static std::unordered_map<std::string, FormPart> parseMultipartForm(const std::string& body, const std::string& contentType);
    static std::unordered_map<std::string, FormPart> parseUrlEncodedForm(const std::string& body);
    static std::string urlDecode(const std::string& s);
    static std::string sanitizeUploadedText(const std::string& raw);

    // Simple JSON helpers for C++ API
    std::string extractJsonField(const std::string& json, const std::string& field);
    std::string unescapeJsonString(const std::string& s);
    std::string escapeJsonString(const std::string& s);
    std::string buildAnalysisJsonResponse(const MatchResult& result);
    std::string buildWebPostingJson(const WebJobPosting& p);
    std::string buildWebSearchJsonResponse(const WebJobSearchResult& searchRes, const MatchResult* optionalMatch);

    // Pure C++ Server-Side HTML Rendering (Zero JavaScript)
    static std::string escapeHtml(const std::string& s);
    static std::string getSampleResume(const std::string& key);
    static std::string getSampleResumeMeta(const std::string& key);
    static std::string getPredefinedJob(const std::string& key);
    std::string buildHtmlPage(const std::string& activeSample,
                              const std::string& activeJobKey,
                              const std::string& resumeText,
                              const std::string& resumeMeta,
                              const MatchResult* result,
                              const std::string& errorMessage,
                              const WebSearchPageState& webState = WebSearchPageState()) const;
};

#endif // HTTP_SERVER_H
