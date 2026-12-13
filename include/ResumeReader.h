#ifndef RESUME_READER_H
#define RESUME_READER_H

#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include "SkillDatabase.h"

struct ResumeSection {
    std::string name;
    std::string content;
};

class ResumeReader {
public:
    ResumeReader();
    
    // File / String loaders
    bool loadFromFile(const std::string& filePath);
    void loadFromText(const std::string& text, const std::string& candidateName = "Candidate");
    
    // Extracted attributes
    const std::string& getCandidateName() const;
    const std::string& getRawContent() const;
    const std::string& getCleanedContent() const;
    const std::vector<ResumeSection>& getSections() const;
    const std::unordered_set<std::string>& getDetectedSkills() const;
    
    // Extract skills present in the resume based on the database
    void extractSkills(const SkillDatabase& db);

    // Helper functions
    static std::string sanitizeText(const std::string& input);

private:
    std::string candidateName;
    std::string rawContent;
    std::string cleanedContent;
    std::vector<ResumeSection> sections;
    std::unordered_set<std::string> detectedSkills; // canonical names
    
    void parseSections();
    void guessCandidateName();
};

#endif // RESUME_READER_H
