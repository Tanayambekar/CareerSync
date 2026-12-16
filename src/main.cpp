#include "HttpServer.h"
#include "SkillDatabase.h"
#include "WebJobSearcher.h"
#include "ResumeReader.h"
#include "JobDescription.h"
#include "MatchingEngine.h"
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <string>

static int runCliWebSearch(const std::string& company, const std::string& jobTitle, const std::string& resumePath,
                           const std::string& location) {
    SkillDatabase skillDb;
    WebJobSearcher searcher;

    std::cout << "\n======================================================================\n";
    std::cout << "          CAREERSYNC C++ LIVE WEB JOB SEARCH ENGINE\n";
    std::cout << "======================================================================\n";
    std::cout << "Searching web for: \"" << jobTitle << "\" @ \"" << company << "\""
              << (location.empty() ? "" : " in \"" + location + "\"") << "...\n\n";

    WebJobSearchResult res = searcher.searchJob(company, jobTitle, skillDb, location);

    std::cout << "[Web Sources Checked]\n";
    for (const auto& log : res.sourceLogs) {
        std::cout << "  - " << std::left << std::setw(26) << log.sourceName
                  << " | HTTP " << std::setw(3) << log.httpStatus
                  << " | " << log.note << "\n";
    }

    std::cout << "\n[Affirmation of Retrieval]\n";
    std::cout << "  Status  : " << res.status << "\n";
    std::cout << "  Affirmed: " << (res.affirmed ? "YES - JOB OFFER FOUND ON WEB" : "NO") << "\n";
    std::cout << "  Message : " << res.affirmationMessage << "\n";

    if (res.affirmed) {
        const auto& job = res.bestMatch;
        std::cout << "\n[Retrieved Job Posting]\n";
        std::cout << "  Title   : " << job.title << "\n";
        std::cout << "  Company : " << job.company << "\n";
        if (!job.location.empty()) std::cout << "  Location: " << job.location << "\n";
        std::cout << "  Source  : " << job.source << "\n";
        if (!job.url.empty()) std::cout << "  URL     : " << job.url << "\n";

        std::cout << "\n[Skills Needed (" << job.extractedSkills.size() << ")]\n";
        for (const auto& sk : job.extractedSkills) {
            std::string prio = (sk.priority == RequirementPriority::MUST_HAVE) ? "MUST-HAVE" : "GOOD-TO-HAVE";
            std::cout << "  * " << std::left << std::setw(28) << sk.canonicalName << " [" << prio << "]\n";
        }

        std::cout << "\n[Requirements Extracted]\n";
        for (size_t i = 0; i < job.requirementLines.size(); ++i) {
            std::cout << "  " << (i + 1) << ". " << job.requirementLines[i] << "\n";
        }

        if (!resumePath.empty()) {
            ResumeReader resume;
            if (resume.loadFromFile(resumePath)) {
                resume.extractSkills(skillDb);
                JobDescription jd;
                jd.loadFromText(job.cleanDescription, job.title, job.company);
                jd.extractRequirements(skillDb);
                MatchingEngine engine;
                MatchResult mr = engine.analyze(resume, jd, skillDb);
                std::cout << "\n[Resume Compatibility Summary]\n";
                std::cout << "  Candidate : " << mr.candidateName << "\n";
                std::cout << "  Fit Score : " << std::fixed << std::setprecision(1) << mr.weightedMatchPercentage << "% (" << mr.overallReadinessRating << ")\n";
                std::cout << "  Matched   : " << mr.matchedSkills.size() << " | Gaps: " << mr.missingSkills.size() << "\n";
                for (const auto& m : mr.matchedSkills) {
                    std::cout << "    [MATCH] " << m.canonicalName << "\n";
                }
                for (const auto& g : mr.missingSkills) {
                    std::cout << "    [GAP]   " << g.canonicalName << "\n";
                }
            } else {
                std::cerr << "\n[-] Could not open resume file: " << resumePath << "\n";
            }
        }
    } else if (!res.alternativeMatches.empty()) {
        std::cout << "\n[Open Roles Found at " << res.queriedCompany << "]\n";
        for (size_t i = 0; i < res.alternativeMatches.size(); ++i) {
            std::cout << "  " << (i + 1) << ". " << res.alternativeMatches[i].title
                      << " (" << res.alternativeMatches[i].source << ")\n";
        }
    }

    std::cout << "======================================================================\n";
    return res.affirmed ? 0 : 2;
}

int main(int argc, char* argv[]) {
    int port = 8080;

    if (argc > 1) {
        std::string arg = argv[1];
        if (arg == "--help" || arg == "-h") {
            std::cout << "CareerSync - Resume/Job compatibility server & live web job searcher\n"
                      << "Usage:\n"
                      << "  careersync.exe [port]                              Start web UI server (default port: 8080)\n"
                      << "  careersync.exe --server [port]                     Start web UI server\n"
                      << "  careersync.exe --search <company> <role> [resume] [--location <place>]\n"
                      << "                                                     Search live web for job @ company (optionally only in a place)\n";
            return 0;
        }
        if (arg == "--search" && argc >= 4) {
            // Optional: [resume] and --location <place> (in any order after company and role)
            std::string resumePath, location;
            for (int i = 4; i < argc; ++i) {
                std::string a = argv[i];
                if ((a == "--location" || a == "-l") && i + 1 < argc) location = argv[++i];
                else if (resumePath.empty()) resumePath = a;
            }
            return runCliWebSearch(argv[2], argv[3], resumePath, location);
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
