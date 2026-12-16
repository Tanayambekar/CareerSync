#ifndef WEB_JOB_SEARCHER_H
#define WEB_JOB_SEARCHER_H

#include <string>
#include <vector>
#include "JobDescription.h"
#include "SkillDatabase.h"

struct WebJobPosting {
    std::string title;
    std::string company;
    std::string location;
    std::string source;        // e.g., "Greenhouse", "Lever", "Ashby", "SmartRecruiters", "The Muse", "Remotive", "Arbeitnow"
    std::string url;
    std::string postedDate;
    std::string rawDescription;
    std::string cleanDescription;
    double titleMatchScore = 0.0;

    std::vector<std::string> requirementLines;
    std::vector<JobSkillRequirement> extractedSkills;
};

struct SourceCheckLog {
    std::string sourceName;
    std::string queriedUrl;
    int httpStatus = 0;
    int totalJobsAtCompany = 0;
    bool reachable = false;
    std::string note;
};

struct WebJobSearchResult {
    bool success = false;
    bool affirmed = false;
    std::string status;             // "FOUND", "COMPANY_FOUND_ROLE_NOT_MATCHED", "NOT_FOUND", "NETWORK_ERROR"
    std::string affirmationMessage;
    std::string queriedCompany;
    std::string queriedJobTitle;
    std::string queriedLocation;    // empty = no location filter

    WebJobPosting bestMatch;
    std::vector<WebJobPosting> alternativeMatches; // Other matching jobs or other open roles at that company
    std::vector<SourceCheckLog> sourceLogs;
};

class WebJobSearcher {
public:
    WebJobSearcher();

    // Searches live web job APIs in C++ for a specific job at a specific company
    WebJobSearchResult searchJob(const std::string& company,
                                 const std::string& jobTitle,
                                 const SkillDatabase& skillDb,
                                 const std::string& location = "") const;

    // True if a posting's location text matches the wanted place (e.g. "India" also matches "Bengaluru")
    static bool locationMatches(const std::string& postingLocation, const std::string& wanted);

    // Low-level HTTPS/HTTP GET (WinHTTP on Windows, curl pipe on POSIX)
    static bool httpGet(const std::string& url, std::string& outBody, int& outHttpStatus, std::string& outError, int timeoutMs = 8000);

    // Utilities
    static std::string stripHtmlToText(const std::string& html);
    static std::vector<std::string> extractRequirementLines(const std::string& cleanText);
    static std::string urlEncode(const std::string& value);

private:
    std::vector<std::string> generateCompanySlugs(const std::string& company) const;
    double scoreTitleMatch(const std::string& queriedTitle, const std::string& candidateTitle) const;
    bool companyNameMatches(const std::string& queriedCompany, const std::string& candidateCompany) const;

    // Individual ATS / Public Job API searchers
    void searchGreenhouse(const std::vector<std::string>& slugs, const std::string& company, const std::string& jobTitle,
                          std::vector<WebJobPosting>& allCompanyJobs, std::vector<SourceCheckLog>& logs) const;
    void searchLever(const std::vector<std::string>& slugs, const std::string& company, const std::string& jobTitle,
                     std::vector<WebJobPosting>& allCompanyJobs, std::vector<SourceCheckLog>& logs) const;
    void searchAshby(const std::vector<std::string>& slugs, const std::string& company, const std::string& jobTitle,
                     std::vector<WebJobPosting>& allCompanyJobs, std::vector<SourceCheckLog>& logs) const;
    void searchSmartRecruiters(const std::vector<std::string>& slugs, const std::string& company, const std::string& jobTitle,
                               std::vector<WebJobPosting>& allCompanyJobs, std::vector<SourceCheckLog>& logs) const;
    void searchTheMuse(const std::string& company, const std::string& jobTitle,
                       std::vector<WebJobPosting>& allCompanyJobs, std::vector<SourceCheckLog>& logs) const;
    void searchRemotive(const std::string& company, const std::string& jobTitle,
                        std::vector<WebJobPosting>& allCompanyJobs, std::vector<SourceCheckLog>& logs) const;
    void searchArbeitnow(const std::string& company, const std::string& jobTitle,
                         std::vector<WebJobPosting>& allCompanyJobs, std::vector<SourceCheckLog>& logs) const;
};

#endif // WEB_JOB_SEARCHER_H
