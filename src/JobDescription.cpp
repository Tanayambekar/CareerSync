#include "JobDescription.h"
#include <fstream>
#include <sstream>
#include <algorithm>
#include <cctype>

JobDescription::JobDescription() : jobTitle("Software Engineer"), company("Hiring Company") {}

bool JobDescription::loadFromFile(const std::string& filePath) {
    std::ifstream in(filePath);
    if (!in.is_open()) return false;

    std::stringstream ss;
    ss << in.rdbuf();
    loadFromText(ss.str());
    return true;
}

void JobDescription::loadFromText(const std::string& text, const std::string& title, const std::string& comp) {
    rawContent = text;
    jobTitle = title;
    company = comp;
    guessTitleAndCompany();
}

void JobDescription::guessTitleAndCompany() {
    std::stringstream ss(rawContent);
    std::string line;
    while (std::getline(ss, line)) {
        size_t first = line.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) continue;
        size_t last = line.find_last_not_of(" \t\r\n");
        std::string trimmed = line.substr(first, (last - first + 1));
        
        std::string lower = trimmed;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c){ return std::tolower(c); });
        
        if (lower.find("title:") != std::string::npos || lower.find("role:") != std::string::npos || lower.find("position:") != std::string::npos) {
            size_t colon = trimmed.find(':');
            if (colon != std::string::npos && colon + 1 < trimmed.length()) {
                jobTitle = trimmed.substr(colon + 1);
                // trim title
                size_t tf = jobTitle.find_first_not_of(" \t");
                if (tf != std::string::npos) jobTitle = jobTitle.substr(tf);
            }
        }
        else if (lower.find("company:") != std::string::npos || lower.find("organization:") != std::string::npos) {
            size_t colon = trimmed.find(':');
            if (colon != std::string::npos && colon + 1 < trimmed.length()) {
                company = trimmed.substr(colon + 1);
                size_t tf = company.find_first_not_of(" \t");
                if (tf != std::string::npos) company = company.substr(tf);
            }
        }
    }
}

static bool matchSubstrBoundaries(const std::string& textLower, const std::string& tokenLower, size_t& foundPos) {
    size_t pos = 0;
    while ((pos = textLower.find(tokenLower, pos)) != std::string::npos) {
        bool leftBound = false;
        if (pos == 0) {
            leftBound = true;
        } else {
            char before = textLower[pos - 1];
            if (!std::isalnum(static_cast<unsigned char>(before)) && before != '+' && before != '#') {
                leftBound = true;
            }
        }
        
        size_t endPos = pos + tokenLower.length();
        bool rightBound = false;
        if (endPos >= textLower.length()) {
            rightBound = true;
        } else {
            char after = textLower[endPos];
            if (!std::isalnum(static_cast<unsigned char>(after)) && after != '+' && after != '#') {
                rightBound = true;
            }
        }
        
        if (leftBound && rightBound) {
            foundPos = pos;
            return true;
        }
        pos += tokenLower.length();
    }
    return false;
}

void JobDescription::extractRequirements(const SkillDatabase& db) {
    requirements.clear();
    std::unordered_set<std::string> seen;

    std::string textLower = rawContent;
    std::transform(textLower.begin(), textLower.end(), textLower.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });

    for (const auto& pair : db.getAllSkills()) {
        const SkillInfo& info = pair.second;
        
        std::string canonLower = info.canonicalName;
        std::transform(canonLower.begin(), canonLower.end(), canonLower.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });

        size_t matchPos = std::string::npos;
        bool found = matchSubstrBoundaries(textLower, canonLower, matchPos);
        if (!found) {
            for (const auto& alias : info.aliases) {
                std::string aliasLower = alias;
                std::transform(aliasLower.begin(), aliasLower.end(), aliasLower.begin(), [](unsigned char c) {
                    return static_cast<char>(std::tolower(c));
                });
                if (matchSubstrBoundaries(textLower, aliasLower, matchPos)) {
                    found = true;
                    break;
                }
            }
        }

        if (found && seen.find(info.canonicalName) == seen.end()) {
            seen.insert(info.canonicalName);
            
            // Context priority estimation: look at preceding 150 characters
            RequirementPriority priority = RequirementPriority::MUST_HAVE;
            double weight = info.defaultWeight;
            
            size_t windowStart = (matchPos > 120) ? (matchPos - 120) : 0;
            std::string context = textLower.substr(windowStart, (matchPos - windowStart));
            
            if (context.find("preferred") != std::string::npos ||
                context.find("plus") != std::string::npos ||
                context.find("nice to have") != std::string::npos ||
                context.find("good to have") != std::string::npos ||
                context.find("bonus") != std::string::npos) {
                priority = RequirementPriority::GOOD_TO_HAVE;
                weight *= 0.65;
            } else if (context.find("must") != std::string::npos ||
                       context.find("required") != std::string::npos ||
                       context.find("core") != std::string::npos ||
                       context.find("essential") != std::string::npos) {
                priority = RequirementPriority::MUST_HAVE;
                weight *= 1.2;
            }
            
            requirements.push_back({info.canonicalName, priority, weight});
        }
    }
}

void JobDescription::setSkillPriority(const std::string& skillName, RequirementPriority priority) {
    for (auto& req : requirements) {
        if (req.canonicalName == skillName) {
            req.priority = priority;
            if (priority == RequirementPriority::MUST_HAVE) req.weight = 1.0;
            else if (priority == RequirementPriority::GOOD_TO_HAVE) req.weight = 0.6;
            else req.weight = 0.3;
            break;
        }
    }
}

void JobDescription::addRequirement(const std::string& skillName, RequirementPriority priority, double weight) {
    for (auto& req : requirements) {
        if (req.canonicalName == skillName) {
            req.priority = priority;
            req.weight = weight;
            return;
        }
    }
    requirements.push_back({skillName, priority, weight});
}

const std::string& JobDescription::getJobTitle() const { return jobTitle; }
const std::string& JobDescription::getCompany() const { return company; }
const std::string& JobDescription::getRawContent() const { return rawContent; }
const std::vector<JobSkillRequirement>& JobDescription::getRequirements() const { return requirements; }
