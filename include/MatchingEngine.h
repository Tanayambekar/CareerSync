#ifndef MATCHING_ENGINE_H
#define MATCHING_ENGINE_H

#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include "ResumeReader.h"
#include "JobDescription.h"
#include "SkillDatabase.h"

struct SkillStatus {
    std::string canonicalName;
    SkillCategory category;
    RequirementPriority priority;
    double weight;
};

struct CategoryBreakdown {
    int matchedCount = 0;
    int totalCount = 0;
    double earnedWeight = 0.0;
    double totalWeight = 0.0;
};

struct MatchResult {
    std::string candidateName;
    std::string jobTitle;
    std::string company;
    
    double simpleMatchPercentage = 0.0;    // Equal-weight ratio (matched / total)
    double weightedMatchPercentage = 0.0;  // Weight-based score
    
    std::vector<SkillStatus> matchedSkills;
    std::vector<SkillStatus> missingSkills;
    std::vector<std::string> extraResumeSkills;
    
    std::unordered_map<std::string, CategoryBreakdown> categoryBreakdown;
    std::vector<std::string> tailoredSuggestions;
    
    std::string overallReadinessRating; // High Match, Moderate Fit, Needs Development
};

class MatchingEngine {
public:
    MatchingEngine();
    
    MatchResult analyze(const ResumeReader& resume, const JobDescription& job, const SkillDatabase& db) const;
    
    // Batch analysis: rank multiple jobs for one resume
    std::vector<MatchResult> analyzeMultiple(const ResumeReader& resume, const std::vector<JobDescription>& jobs, const SkillDatabase& db) const;

private:
    void generateSuggestions(MatchResult& result, const SkillDatabase& db) const;
    std::string calculateReadiness(double weightedScore) const;
};

#endif // MATCHING_ENGINE_H
