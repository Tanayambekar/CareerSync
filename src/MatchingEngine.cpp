#include "MatchingEngine.h"
#include <iomanip>
#include <sstream>
#include <algorithm>

MatchingEngine::MatchingEngine() {}

std::string MatchingEngine::calculateReadiness(double weightedScore) const {
    if (weightedScore >= 80.0) return "High Match (Ready to Apply)";
    if (weightedScore >= 60.0) return "Moderate Fit (Solid Foundation, Minor Gaps)";
    if (weightedScore >= 40.0) return "Needs Development (Several Key Skills Missing)";
    return "Low Match (Significant Upskilling Recommended)";
}

MatchResult MatchingEngine::analyze(const ResumeReader& resume, const JobDescription& job, const SkillDatabase& db) const {
    MatchResult result;
    result.candidateName = resume.getCandidateName();
    result.jobTitle = job.getJobTitle();
    result.company = job.getCompany();

    const auto& resumeSkills = resume.getDetectedSkills();
    const auto& jobReqs = job.getRequirements();

    double totalWeight = 0.0;
    double earnedWeight = 0.0;
    int matchedCount = 0;

    for (const auto& req : jobReqs) {
        totalWeight += req.weight;
        SkillCategory cat = db.getCategory(req.canonicalName);
        std::string catName = db.getCategoryName(cat);

        result.categoryBreakdown[catName].totalCount++;
        result.categoryBreakdown[catName].totalWeight += req.weight;

        if (resumeSkills.find(req.canonicalName) != resumeSkills.end()) {
            matchedCount++;
            earnedWeight += req.weight;
            result.matchedSkills.push_back({req.canonicalName, cat, req.priority, req.weight});
            result.categoryBreakdown[catName].matchedCount++;
            result.categoryBreakdown[catName].earnedWeight += req.weight;
        } else {
            result.missingSkills.push_back({req.canonicalName, cat, req.priority, req.weight});
        }
    }

    // Identify additional resume skills not strictly requested in the job description
    for (const auto& skill : resumeSkills) {
        bool inJob = false;
        for (const auto& req : jobReqs) {
            if (req.canonicalName == skill) {
                inJob = true;
                break;
            }
        }
        if (!inJob) {
            result.extraResumeSkills.push_back(skill);
        }
    }

    if (!jobReqs.empty()) {
        result.simpleMatchPercentage = (static_cast<double>(matchedCount) / jobReqs.size()) * 100.0;
    }
    if (totalWeight > 0.0) {
        result.weightedMatchPercentage = (earnedWeight / totalWeight) * 100.0;
    }

    result.overallReadinessRating = calculateReadiness(result.weightedMatchPercentage);
    generateSuggestions(result, db);

    return result;
}

void MatchingEngine::generateSuggestions(MatchResult& result, const SkillDatabase& db) const {
    result.tailoredSuggestions.clear();

    // 1. Critical Missing Skills
    std::vector<std::string> criticalMissing;
    std::vector<std::string> goodToHaveMissing;

    for (const auto& s : result.missingSkills) {
        if (s.priority == RequirementPriority::MUST_HAVE) {
            criticalMissing.push_back(s.canonicalName);
        } else {
            goodToHaveMissing.push_back(s.canonicalName);
        }
    }

    if (!criticalMissing.empty()) {
        std::string msg = "High Priority Gap: The job specifically requires core skill(s): ";
        for (size_t i = 0; i < criticalMissing.size(); ++i) {
            msg += criticalMissing[i] + (i + 1 < criticalMissing.size() ? ", " : ".");
        }
        msg += " If you have project or coursework experience in these, ensure you add them to your 'Technical Skills' or 'Projects' section.";
        result.tailoredSuggestions.push_back(msg);
    }

    if (!goodToHaveMissing.empty()) {
        std::string msg = "Recommended Enhancements: The job lists preferred qualifications: ";
        for (size_t i = 0; i < goodToHaveMissing.size(); ++i) {
            msg += goodToHaveMissing[i] + (i + 1 < goodToHaveMissing.size() ? ", " : ".");
        }
        msg += " Demonstrating exposure or a micro-project with these can give you a strong competitive edge.";
        result.tailoredSuggestions.push_back(msg);
    }

    // 2. Extra Skills Leverage
    if (!result.extraResumeSkills.empty()) {
        std::string msg = "Valuable Bonus Competencies: Your resume exhibits strengths in ";
        size_t count = std::min<size_t>(result.extraResumeSkills.size(), 4);
        for (size_t i = 0; i < count; ++i) {
            msg += result.extraResumeSkills[i] + (i + 1 < count ? ", " : ".");
        }
        msg += " Emphasize how these complementary skills enable you to solve broader engineering challenges.";
        result.tailoredSuggestions.push_back(msg);
    }

    // 3. Actionable Resume Tailoring Tip
    if (result.weightedMatchPercentage < 70.0) {
        result.tailoredSuggestions.push_back("Action Tip: Use standard terminology (e.g. 'Data Structures & Algorithms', 'C++', 'Git') directly matching the job posting keywords so applicant screening systems and recruiters immediately recognize your match.");
    } else {
        result.tailoredSuggestions.push_back("Strong Fit: Your skill profile is well-aligned! Quantify your project impact with metrics (e.g., performance improvements, test coverage) to stand out even further.");
    }
}

std::vector<MatchResult> MatchingEngine::analyzeMultiple(const ResumeReader& resume, const std::vector<JobDescription>& jobs, const SkillDatabase& db) const {
    std::vector<MatchResult> results;
    for (const auto& job : jobs) {
        results.push_back(analyze(resume, job, db));
    }

    // Sort descending by weighted match score
    std::sort(results.begin(), results.end(), [](const MatchResult& a, const MatchResult& b) {
        return a.weightedMatchPercentage > b.weightedMatchPercentage;
    });

    return results;
}
