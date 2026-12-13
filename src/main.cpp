#include "HttpServer.h"
#include <cstdlib>
#include <iostream>
#include <string>

int main(int argc, char* argv[]) {
    int port = 8080;

    if (argc > 1) {
        std::string arg = argv[1];
        if (arg == "--help" || arg == "-h") {
            std::cout << "CareerSync - Resume/Job compatibility server\n"
                      << "Usage: careersync.exe [port]   (default port: 8080)\n";
            return 0;
        }
        // Accept both "careersync.exe 9000" and "careersync.exe --server 9000"
        if (arg == "--server" || arg == "-s") {
            arg = (argc > 2) ? argv[2] : "";
        }
        if (!arg.empty()) {
            int p = std::atoi(arg.c_str());
            if (p > 0 && p < 65536) port = p;
        }
    }

    HttpServer server(port);
    return server.start() ? 0 : 1;
}
