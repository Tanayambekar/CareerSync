#ifndef JOB_DESCRIPTION_H
#define JOB_DESCRIPTION_H

#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include "SkillDatabase.h"

enum class RequirementPriority {
    MUST_HAVE,     // Weight 1.0
    GOOD_TO_HAVE,  // Weight 0.6
    OPTIONAL       // Weight 0.3
};

struct JobSkillRequirement {
    std::string canonicalName;
    RequirementPriority priority;
    double weight;
};

class JobDescription {
public:
    JobDescription();
    
    bool loadFromFile(const std::string& filePath);
    void loadFromText(const std::string& text, const std::string& title = "Job Role", const std::string& company = "Company");
    
    // Properties
    const std::string& getJobTitle() const;
    const std::string& getCompany() const;
    const std::string& getRawContent() const;
    const std::vector<JobSkillRequirement>& getRequirements() const;
    
    // Skill extraction from job posting
    void extractRequirements(const SkillDatabase& db);
    
    // Manual tuning
    void setSkillPriority(const std::string& skillName, RequirementPriority priority);
    void addRequirement(const std::string& skillName, RequirementPriority priority, double weight);

private:
    std::string jobTitle;
    std::string company;
    std::string rawContent;
    std::vector<JobSkillRequirement> requirements;
    
    void guessTitleAndCompany();
};

#endif // JOB_DESCRIPTION_H
