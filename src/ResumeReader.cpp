#include "ResumeReader.h"
#include <fstream>
#include <sstream>
#include <algorithm>
#include <cctype>
#include <regex>

ResumeReader::ResumeReader() : candidateName("Candidate") {}

std::string ResumeReader::sanitizeText(const std::string& input) {
    std::string out;
    out.reserve(input.size());
    for (char ch : input) {
        if (ch == '\r') continue;
        if (ch == '\t') out += ' ';
        else out += ch;
    }
    return out;
}

bool ResumeReader::loadFromFile(const std::string& filePath) {
    std::ifstream in(filePath);
    if (!in.is_open()) return false;

    std::stringstream ss;
    ss << in.rdbuf();
    loadFromText(ss.str());
    return true;
}

void ResumeReader::loadFromText(const std::string& text, const std::string& name) {
    rawContent = text;
    cleanedContent = sanitizeText(text);
    candidateName = name;
    
    guessCandidateName();
    parseSections();
}

void ResumeReader::guessCandidateName() {
    std::stringstream ss(cleanedContent);
    std::string line;
    while (std::getline(ss, line)) {
        // Trim leading and trailing whitespace
        size_t first = line.find_first_not_of(" \t\n\r");
        if (first == std::string::npos) continue;
        size_t last = line.find_last_not_of(" \t\n\r");
        std::string trimmed = line.substr(first, (last - first + 1));
        
        // Skip obvious header titles or email/phone lines
        std::string lower = trimmed;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c){ return std::tolower(c); });
        
        if (lower.find("resume") != std::string::npos ||
            lower.find("curriculum") != std::string::npos ||
            lower.find("@") != std::string::npos ||
            lower.find("phone") != std::string::npos ||
            lower.find("github") != std::string::npos) {
            continue;
        }
        
        if (trimmed.length() > 2 && trimmed.length() < 40) {
            candidateName = trimmed;
            break;
        }
    }
}

void ResumeReader::parseSections() {
    sections.clear();
    std::stringstream ss(cleanedContent);
    std::string line;
    
    std::string currentSection = "Header / General";
    std::string currentContent = "";
    
    const std::vector<std::string> knownHeaders = {
        "SKILLS", "TECHNICAL SKILLS", "EDUCATION", "EXPERIENCE",
        "WORK EXPERIENCE", "PROJECTS", "ACADEMIC PROJECTS",
        "CERTIFICATIONS", "ACHIEVEMENTS", "SUMMARY", "OBJECTIVE"
    };
    
    while (std::getline(ss, line)) {
        std::string trimmed = line;
        size_t first = trimmed.find_first_not_of(" \t\r\n");
        if (first != std::string::npos) {
            size_t last = trimmed.find_last_not_of(" \t\r\n");
            trimmed = trimmed.substr(first, (last - first + 1));
        } else {
            trimmed = "";
        }
        
        std::string upperTrim = trimmed;
        std::transform(upperTrim.begin(), upperTrim.end(), upperTrim.begin(), [](unsigned char c){ return std::toupper(c); });
        
        bool isHeader = false;
        for (const auto& hdr : knownHeaders) {
            if (upperTrim == hdr || upperTrim == (hdr + ":") || upperTrim == ("-- " + hdr + " --")) {
                if (!currentContent.empty()) {
                    sections.push_back({currentSection, currentContent});
                    currentContent.clear();
                }
                currentSection = hdr;
                isHeader = true;
                break;
            }
        }
        
        if (!isHeader) {
            currentContent += line + "\n";
        }
    }
    
    if (!currentContent.empty()) {
        sections.push_back({currentSection, currentContent});
    }
}

static bool matchTokenExact(const std::string& textLower, const std::string& tokenLower) {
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
            return true;
        }
        pos += tokenLower.length();
    }
    return false;
}

void ResumeReader::extractSkills(const SkillDatabase& db) {
    detectedSkills.clear();
    
    std::string textLower = cleanedContent;
    std::transform(textLower.begin(), textLower.end(), textLower.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    
    for (const auto& pair : db.getAllSkills()) {
        const SkillInfo& info = pair.second;
        
        std::string canonLower = info.canonicalName;
        std::transform(canonLower.begin(), canonLower.end(), canonLower.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        
        bool found = matchTokenExact(textLower, canonLower);
        if (!found) {
            for (const auto& alias : info.aliases) {
                std::string aliasLower = alias;
                std::transform(aliasLower.begin(), aliasLower.end(), aliasLower.begin(), [](unsigned char c) {
                    return static_cast<char>(std::tolower(c));
                });
                if (matchTokenExact(textLower, aliasLower)) {
                    found = true;
                    break;
                }
            }
        }
        
        if (found) {
            detectedSkills.insert(info.canonicalName);
        }
    }
}

const std::string& ResumeReader::getCandidateName() const { return candidateName; }
const std::string& ResumeReader::getRawContent() const { return rawContent; }
const std::string& ResumeReader::getCleanedContent() const { return cleanedContent; }
const std::vector<ResumeSection>& ResumeReader::getSections() const { return sections; }
const std::unordered_set<std::string>& ResumeReader::getDetectedSkills() const { return detectedSkills; }
