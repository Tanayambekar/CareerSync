#include "SkillDatabase.h"
#include <fstream>
#include <sstream>
#include <algorithm>
#include <cctype>

SkillDatabase::SkillDatabase() {
    loadDefaultSkills();
}

std::string SkillDatabase::toLower(const std::string& s) {
    std::string result = s;
    std::transform(result.begin(), result.end(), result.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return result;
}

void SkillDatabase::registerSkillInternal(const SkillInfo& info) {
    skills[info.canonicalName] = info;
    aliasToCanonical[toLower(info.canonicalName)] = info.canonicalName;
    for (const auto& alias : info.aliases) {
        aliasToCanonical[toLower(alias)] = info.canonicalName;
    }
}

void SkillDatabase::loadDefaultSkills() {
    skills.clear();
    aliasToCanonical.clear();

    // Programming Languages
    registerSkillInternal({"C++", SkillCategory::PROGRAMMING_LANGUAGE, {"cpp", "cplusplus", "c++11", "c++14", "c++17", "c++20"}, 1.0});
    registerSkillInternal({"C", SkillCategory::PROGRAMMING_LANGUAGE, {"c language", "ansi c"}, 0.9});
    registerSkillInternal({"Python", SkillCategory::PROGRAMMING_LANGUAGE, {"py", "python3", "python2"}, 1.0});
    registerSkillInternal({"Java", SkillCategory::PROGRAMMING_LANGUAGE, {"core java", "java 8", "java 11", "java 17"}, 1.0});
    registerSkillInternal({"JavaScript", SkillCategory::PROGRAMMING_LANGUAGE, {"js", "es6", "vanilla js", "ecmascript"}, 0.9});
    registerSkillInternal({"TypeScript", SkillCategory::PROGRAMMING_LANGUAGE, {"ts"}, 0.9});
    registerSkillInternal({"C#", SkillCategory::PROGRAMMING_LANGUAGE, {"csharp", "c# .net"}, 0.9});
    registerSkillInternal({"Go", SkillCategory::PROGRAMMING_LANGUAGE, {"golang"}, 0.9});
    registerSkillInternal({"Rust", SkillCategory::PROGRAMMING_LANGUAGE, {"rustlang"}, 0.9});
    registerSkillInternal({"SQL", SkillCategory::PROGRAMMING_LANGUAGE, {"structured query language"}, 1.0});
    registerSkillInternal({"HTML", SkillCategory::PROGRAMMING_LANGUAGE, {"html5"}, 0.7});
    registerSkillInternal({"CSS", SkillCategory::PROGRAMMING_LANGUAGE, {"css3", "tailwind", "tailwind css", "scss", "sass"}, 0.7});
    registerSkillInternal({"PHP", SkillCategory::PROGRAMMING_LANGUAGE, {"php7", "php8"}, 0.8});
    registerSkillInternal({"Scala", SkillCategory::PROGRAMMING_LANGUAGE, {"scala lang"}, 0.8});
    registerSkillInternal({"Ruby", SkillCategory::PROGRAMMING_LANGUAGE, {"ruby on rails", "rails"}, 0.8});
    registerSkillInternal({"Swift", SkillCategory::PROGRAMMING_LANGUAGE, {"swiftui", "ios"}, 0.8});
    registerSkillInternal({"Kotlin", SkillCategory::PROGRAMMING_LANGUAGE, {"android kotlin"}, 0.8});

    // Frameworks & Libraries
    registerSkillInternal({"React", SkillCategory::FRAMEWORK_LIBRARY, {"reactjs", "react.js"}, 0.9});
    registerSkillInternal({"Next.js", SkillCategory::FRAMEWORK_LIBRARY, {"nextjs"}, 0.8});
    registerSkillInternal({"Node.js", SkillCategory::FRAMEWORK_LIBRARY, {"nodejs", "node"}, 0.9});
    registerSkillInternal({"Express.js", SkillCategory::FRAMEWORK_LIBRARY, {"express", "expressjs"}, 0.8});
    registerSkillInternal({"Django", SkillCategory::FRAMEWORK_LIBRARY, {"django framework"}, 0.9});
    registerSkillInternal({"Flask", SkillCategory::FRAMEWORK_LIBRARY, {"flask python"}, 0.8});
    registerSkillInternal({"FastAPI", SkillCategory::FRAMEWORK_LIBRARY, {"fast api"}, 0.8});
    registerSkillInternal({"Spring Boot", SkillCategory::FRAMEWORK_LIBRARY, {"spring", "springboot"}, 0.9});
    registerSkillInternal({"Qt", SkillCategory::FRAMEWORK_LIBRARY, {"qt5", "qt6", "qt widgets"}, 0.9});
    registerSkillInternal({".NET", SkillCategory::FRAMEWORK_LIBRARY, {"dotnet", ".net core", "asp.net"}, 0.9});
    registerSkillInternal({"Angular", SkillCategory::FRAMEWORK_LIBRARY, {"angularjs", "angular 2+"}, 0.9});
    registerSkillInternal({"Vue.js", SkillCategory::FRAMEWORK_LIBRARY, {"vue", "vuejs"}, 0.8});
    registerSkillInternal({"PyTorch", SkillCategory::FRAMEWORK_LIBRARY, {"torch"}, 0.9});
    registerSkillInternal({"TensorFlow", SkillCategory::FRAMEWORK_LIBRARY, {"tf", "keras"}, 0.9});
    registerSkillInternal({"Apache Spark", SkillCategory::FRAMEWORK_LIBRARY, {"spark", "pyspark"}, 0.9});

    // Databases
    registerSkillInternal({"MySQL", SkillCategory::DATABASE, {"my sql"}, 0.9});
    registerSkillInternal({"PostgreSQL", SkillCategory::DATABASE, {"postgres", "pgsql"}, 0.9});
    registerSkillInternal({"MongoDB", SkillCategory::DATABASE, {"mongo", "nosql"}, 0.9});
    registerSkillInternal({"SQLite", SkillCategory::DATABASE, {"sqlite3"}, 0.8});
    registerSkillInternal({"Redis", SkillCategory::DATABASE, {"redis cache"}, 0.8});
    registerSkillInternal({"Oracle DB", SkillCategory::DATABASE, {"oracle", "plsql", "pl/sql"}, 0.8});

    // CS Fundamentals
    registerSkillInternal({"Data Structures & Algorithms", SkillCategory::CS_FUNDAMENTALS, 
        {"dsa", "data structures", "algorithms", "problem solving with dsa", "ds & algo"}, 1.0});
    registerSkillInternal({"Object-Oriented Programming", SkillCategory::CS_FUNDAMENTALS, 
        {"oop", "oops", "object oriented design", "ood"}, 1.0});
    registerSkillInternal({"Database Management Systems", SkillCategory::CS_FUNDAMENTALS, 
        {"dbms", "database management", "relational database design"}, 0.9});
    registerSkillInternal({"Operating Systems", SkillCategory::CS_FUNDAMENTALS, 
        {"os", "operating system concepts", "process management", "multithreading", "concurrency"}, 0.9});
    registerSkillInternal({"Computer Networks", SkillCategory::CS_FUNDAMENTALS, 
        {"cn", "networking", "tcp/ip", "http/https", "socket programming"}, 0.8});
    registerSkillInternal({"System Design", SkillCategory::CS_FUNDAMENTALS, 
        {"distributed systems", "high level design", "low level design", "hld", "lld", "microservices"}, 0.9});
    registerSkillInternal({"Machine Learning", SkillCategory::CS_FUNDAMENTALS,
        {"ml", "deep learning", "nlp", "llm", "llms"}, 0.9});
    registerSkillInternal({"Data Analysis", SkillCategory::CS_FUNDAMENTALS,
        {"data analytics", "data pipelines", "etl", "analytics"}, 0.8});

    // Tools & DevOps
    registerSkillInternal({"Git", SkillCategory::DEVOPS_TOOLS, {"github", "gitlab", "version control", "git cli"}, 1.0});
    registerSkillInternal({"Docker", SkillCategory::DEVOPS_TOOLS, {"containerization", "containers", "dockerfile"}, 0.9});
    registerSkillInternal({"Kubernetes", SkillCategory::DEVOPS_TOOLS, {"k8s"}, 0.8});
    registerSkillInternal({"Terraform", SkillCategory::DEVOPS_TOOLS, {"iac", "infrastructure as code"}, 0.8});
    registerSkillInternal({"Kafka", SkillCategory::DEVOPS_TOOLS, {"apache kafka", "event streaming"}, 0.8});
    registerSkillInternal({"Linux", SkillCategory::DEVOPS_TOOLS, {"unix", "ubuntu", "bash", "shell scripting"}, 0.9});
    registerSkillInternal({"CI/CD", SkillCategory::DEVOPS_TOOLS, {"continuous integration", "jenkins", "github actions"}, 0.8});
    registerSkillInternal({"CMake", SkillCategory::DEVOPS_TOOLS, {"make", "cmake build"}, 0.8});
    registerSkillInternal({"Unit Testing", SkillCategory::DEVOPS_TOOLS, {"pytest", "gtest", "jest", "automated testing", "tdd"}, 0.8});
    registerSkillInternal({"Postman", SkillCategory::DEVOPS_TOOLS, {"api testing", "rest api testing"}, 0.7});

    // Cloud Infrastructure
    registerSkillInternal({"AWS", SkillCategory::CLOUD_INFRASTRUCTURE, {"amazon web services", "ec2", "s3", "lambda"}, 0.9});
    registerSkillInternal({"Azure", SkillCategory::CLOUD_INFRASTRUCTURE, {"microsoft azure"}, 0.8});
    registerSkillInternal({"Google Cloud Platform", SkillCategory::CLOUD_INFRASTRUCTURE, {"gcp", "google cloud"}, 0.8});

    // Web & APIs
    registerSkillInternal({"REST APIs", SkillCategory::WEB_TECHNOLOGY, {"rest", "restful api", "web services", "api development", "apis"}, 0.9});
    registerSkillInternal({"gRPC", SkillCategory::WEB_TECHNOLOGY, {"protobuf", "protocol buffers"}, 0.8});
    registerSkillInternal({"GraphQL", SkillCategory::WEB_TECHNOLOGY, {"graphql api"}, 0.8});
    registerSkillInternal({"JSON", SkillCategory::WEB_TECHNOLOGY, {"json serialization"}, 0.7});

    // Soft Skills
    registerSkillInternal({"Communication Skills", SkillCategory::SOFT_SKILLS, {"verbal communication", "written communication", "presentation"}, 0.6});
    registerSkillInternal({"Team Collaboration", SkillCategory::SOFT_SKILLS, {"teamwork", "team player", "cross-functional collaboration"}, 0.6});
    registerSkillInternal({"Agile / Scrum", SkillCategory::SOFT_SKILLS, {"agile methodology", "scrum", "sprints"}, 0.7});
    registerSkillInternal({"Analytical Thinking", SkillCategory::SOFT_SKILLS, {"critical thinking", "logical thinking"}, 0.6});
}

bool SkillDatabase::isKnownSkill(const std::string& query) const {
    return aliasToCanonical.find(toLower(query)) != aliasToCanonical.end();
}

std::string SkillDatabase::normalizeSkill(const std::string& raw) const {
    auto it = aliasToCanonical.find(toLower(raw));
    if (it != aliasToCanonical.end()) {
        return it->second;
    }
    return "";
}

SkillCategory SkillDatabase::getCategory(const std::string& canonicalName) const {
    auto it = skills.find(canonicalName);
    if (it != skills.end()) {
        return it->second.category;
    }
    return SkillCategory::OTHER;
}

std::string SkillDatabase::getCategoryName(SkillCategory cat) const {
    switch (cat) {
        case SkillCategory::PROGRAMMING_LANGUAGE: return "Programming Languages";
        case SkillCategory::FRAMEWORK_LIBRARY:    return "Frameworks & Libraries";
        case SkillCategory::DATABASE:             return "Databases";
        case SkillCategory::CS_FUNDAMENTALS:      return "CS Fundamentals";
        case SkillCategory::DEVOPS_TOOLS:         return "Tools & DevOps";
        case SkillCategory::CLOUD_INFRASTRUCTURE: return "Cloud Platforms";
        case SkillCategory::WEB_TECHNOLOGY:       return "Web Technologies & APIs";
        case SkillCategory::SOFT_SKILLS:          return "Professional & Soft Skills";
        default:                                  return "Other Technical Skills";
    }
}

double SkillDatabase::getWeight(const std::string& canonicalName) const {
    auto it = skills.find(canonicalName);
    if (it != skills.end()) {
        return it->second.defaultWeight;
    }
    return 0.7;
}

const std::unordered_map<std::string, SkillInfo>& SkillDatabase::getAllSkills() const {
    return skills;
}

void SkillDatabase::addSkill(const std::string& canonicalName, SkillCategory category, const std::vector<std::string>& aliases, double weight) {
    SkillInfo info{canonicalName, category, aliases, weight};
    registerSkillInternal(info);
}

bool SkillDatabase::loadFromFile(const std::string& filePath) {
    std::ifstream file(filePath);
    if (!file.is_open()) return false;

    std::string line;
    while (std::getline(file, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::stringstream ss(line);
        std::string canonical, catStr, weightStr, aliasToken;
        
        if (std::getline(ss, canonical, ',') &&
            std::getline(ss, catStr, ',') &&
            std::getline(ss, weightStr, ',')) {
            
            SkillCategory cat = SkillCategory::OTHER;
            int catInt = std::atoi(catStr.c_str());
            if (catInt >= 0 && catInt <= 7) {
                cat = static_cast<SkillCategory>(catInt);
            }
            double w = std::atof(weightStr.c_str());
            if (w <= 0.0) w = 1.0;

            std::vector<std::string> aliases;
            while (std::getline(ss, aliasToken, ';')) {
                if (!aliasToken.empty()) aliases.push_back(aliasToken);
            }
            addSkill(canonical, cat, aliases, w);
        }
    }
    return true;
}
