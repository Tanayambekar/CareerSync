#ifndef SKILL_DATABASE_H
#define SKILL_DATABASE_H

#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>

enum class SkillCategory {
    PROGRAMMING_LANGUAGE,
    FRAMEWORK_LIBRARY,
    DATABASE,
    DEVOPS_TOOLS,
    CS_FUNDAMENTALS,
    WEB_TECHNOLOGY,
    CLOUD_INFRASTRUCTURE,
    SOFT_SKILLS,
    OTHER
};

struct SkillInfo {
    std::string canonicalName;
    SkillCategory category;
    std::vector<std::string> aliases;
    double defaultWeight; // 1.0 = core, 0.7 = supporting
};

class SkillDatabase {
public:
    SkillDatabase();
    
    // Load skills from internal dictionary or custom file
    void loadDefaultSkills();
    bool loadFromFile(const std::string& filePath);
    
    // Skill lookup
    bool isKnownSkill(const std::string& query) const;
    std::string normalizeSkill(const std::string& raw) const;
    SkillCategory getCategory(const std::string& canonicalName) const;
    std::string getCategoryName(SkillCategory cat) const;
    double getWeight(const std::string& canonicalName) const;

    // Get all registered skills
    const std::unordered_map<std::string, SkillInfo>& getAllSkills() const;
    
    // Add custom skill dynamically
    void addSkill(const std::string& canonicalName, SkillCategory category, const std::vector<std::string>& aliases, double weight = 1.0);

private:
    std::unordered_map<std::string, SkillInfo> skills; // canonicalName -> SkillInfo
    std::unordered_map<std::string, std::string> aliasToCanonical; // lowercase alias -> canonicalName
    
    void registerSkillInternal(const SkillInfo& info);
    static std::string toLower(const std::string& s);
};

#endif // SKILL_DATABASE_H
