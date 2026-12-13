# CareerSync - Resume–Job Compatibility Scoring
**C++ Project-Based Learning (PBL)**

CareerSync scores how well a resume matches a job description. The analysis is done by a **C++ backend**; the web page (`index.html`) is only a thin HTML/CSS front end.

## Architecture

```
[ Browser: index.html ]  --- POST /api/analyze (port 8080) --->  [ careersync.exe ]
  resume + job input                                              • HttpServer     (Winsock2 REST)
  score gauge, skill badges                                       • SkillDatabase  (skills, aliases, categories)
  gaps + recommendations                                          • ResumeReader   (sections, skill extraction)
                                                                  • JobDescription (must-have / preferred)
                                                                  • MatchingEngine (weighted score, gaps)
```

## How to Run
1. Double-click **`start_server.bat`**. It starts the C++ server on port 8080 and opens `http://localhost:8080`.
2. Paste or upload a resume, pick or paste a job description, and click **Run C++ Matching & Gap Analysis**.

To rebuild after editing any `.cpp`/`.h` file, double-click **`build.bat`**
(`g++ -std=c++14 -O2 -Wall -Iinclude src/*.cpp -lws2_32 -o careersync.exe`).

## Project Structure
```
c++ pbl\
├── start_server.bat      # launches server + opens browser
├── build.bat             # compiles careersync.exe
├── careersync.exe        # compiled program
├── index.html            # front end (HTML/CSS/JS)
├── include\              # SkillDatabase.h, ResumeReader.h, JobDescription.h, MatchingEngine.h, HttpServer.h
└── src\                  # matching .cpp files + main.cpp
```

## C++ Concepts Demonstrated
- **OOP:** separate classes for skills, resume, job, matching and server.
- **STL:** `vector`, `unordered_map`, `unordered_set`, `string`, `stringstream`, `<algorithm>`.
- **Network programming:** a socket HTTP server using Winsock2 (`ws2_32`).
- **Weighted scoring:** Must-Have = 1.0x, Good-to-Have = 0.6x, Optional = 0.3x.
- **Normalization:** synonyms such as `cpp`/`cplusplus` → `C++`, `dsa` → `Data Structures & Algorithms`.
