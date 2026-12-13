#ifndef HTTP_SERVER_H
#define HTTP_SERVER_H

#include <string>
#include <winsock2.h>
#include "SkillDatabase.h"
#include "MatchingEngine.h"

class HttpServer {
public:
    HttpServer(int port = 8080);
    ~HttpServer();
    
    bool start();
    void stop();

private:
    int port;
    SOCKET serverSocket;
    bool isRunning;
    
    SkillDatabase skillDb;
    MatchingEngine engine;

    void handleClient(SOCKET clientSocket);
    std::string processRequest(const std::string& requestStr);
    
    // Simple JSON helpers for C++
    std::string extractJsonField(const std::string& json, const std::string& field);
    std::string unescapeJsonString(const std::string& s);
    std::string escapeJsonString(const std::string& s);
    
    std::string buildAnalysisJsonResponse(const MatchResult& result);
    std::string loadFile(const std::string& path);
};

#endif // HTTP_SERVER_H
