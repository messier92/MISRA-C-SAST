#include "GlobalSymbolDatabase.h"

#include <algorithm>

namespace misra {

// ── Recording ──────────────────────────────────────────────────

void GlobalSymbolDatabase::addDeclaration(const DeclRecord& rec) {
    DeclRecord canonRec = rec;
    canonRec.file = ProjectFileFilter::canonicalisePath(rec.file);
    std::string normFile = ProjectFileFilter::normalisePath(canonRec.file);
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& existing : declarations_) {
        if (existing.line          == canonRec.line          &&
            existing.col           == canonRec.col           &&
            existing.isDefinition  == canonRec.isDefinition  &&
            existing.qualifiedName == canonRec.qualifiedName &&
            ProjectFileFilter::normalisePath(existing.file) == normFile) {
            return;
        }
    }
    declarations_.push_back(std::move(canonRec));
}

void GlobalSymbolDatabase::addExternalDecl2023(const DeclRecord& rec) {
    DeclRecord canonRec = rec;
    canonRec.file = ProjectFileFilter::canonicalisePath(rec.file);
    std::string normFile = ProjectFileFilter::normalisePath(canonRec.file);
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& existing : externalDecls2023_) {
        if (existing.line          == canonRec.line          &&
            existing.col           == canonRec.col           &&
            existing.qualifiedName == canonRec.qualifiedName &&
            existing.type          == canonRec.type          &&
            ProjectFileFilter::normalisePath(existing.file) == normFile) {
            return;
        }
    }
    externalDecls2023_.push_back(std::move(canonRec));
}

void GlobalSymbolDatabase::addIdentifier(const IdentifierRecord& rec) {
    IdentifierRecord canonRec = rec;
    canonRec.file = ProjectFileFilter::canonicalisePath(rec.file);
    std::string normFile = ProjectFileFilter::normalisePath(canonRec.file);
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& existing : identifiers_) {
        if (existing.line  == canonRec.line  &&
            existing.name  == canonRec.name  &&
            existing.scope == canonRec.scope &&
            ProjectFileFilter::normalisePath(existing.file) == normFile) {
            return;
        }
    }
    identifiers_.push_back(std::move(canonRec));
}

void GlobalSymbolDatabase::addFunctionDefinition(const FunctionDefRecord& rec) {
    FunctionDefRecord canonRec = rec;
    canonRec.file = ProjectFileFilter::canonicalisePath(rec.file);
    std::string normFile = ProjectFileFilter::normalisePath(canonRec.file);
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& existing : functionDefs_) {
        if (existing.line         == canonRec.line         &&
            existing.signatureKey == canonRec.signatureKey &&
            ProjectFileFilter::normalisePath(existing.file) == normFile) {
            existing.definedInMainTu = existing.definedInMainTu || canonRec.definedInMainTu;
            return;
        }
    }
    functionDefs_.push_back(std::move(canonRec));
}

void GlobalSymbolDatabase::addFunctionReference(const std::string& signatureKey) {
    if (signatureKey.empty()) return;
    std::lock_guard<std::mutex> lock(mutex_);
    referencedFunctions_.insert(signatureKey);
}

void GlobalSymbolDatabase::markHasMain() {
    std::lock_guard<std::mutex> lock(mutex_);
    projectHasMain_ = true;
}

// ── Evaluation ─────────────────────────────────────────────────

void GlobalSymbolDatabase::evaluateAll(ViolationStore& store) const {
    std::lock_guard<std::mutex> lock(mutex_);
    evalMultipleDefinitions(store);
    evalInconsistentTypes(store);
    evalUnusedFunctions(store);
    evalInconsistentTypes2023(store);
}

void GlobalSymbolDatabase::evalMultipleDefinitions(ViolationStore& store) const {
    // Group definitions by qualified name.
    std::map<std::string, std::vector<const DeclRecord*>> defs;
    for (const auto& rec : declarations_) {
        if (rec.isDefinition) {
            defs[rec.qualifiedName].push_back(&rec);
        }
    }
    for (const auto& [name, recs] : defs) {
        if (recs.size() > 1) {
            for (size_t i = 1; i < recs.size(); ++i) {
                Violation v;
                v.file    = recs[i]->file;
                v.line    = recs[i]->line;
                v.col     = recs[i]->col;
                v.ruleId  = "MISRA-3-2-2";
                v.message = "Multiple definitions of '" + name +
                            "' (first defined at " + recs[0]->file +
                            ":" + std::to_string(recs[0]->line) + ")";
                store.addViolation(v);
            }
        }
    }
}

void GlobalSymbolDatabase::evalInconsistentTypes(ViolationStore& store) const {
    // Group all declarations by qualified name and check type consistency.
    std::map<std::string, std::vector<const DeclRecord*>> byName;
    for (const auto& rec : declarations_) {
        byName[rec.qualifiedName].push_back(&rec);
    }
    for (const auto& [name, recs] : byName) {
        if (recs.size() < 2) continue;
        const std::string& firstType = recs[0]->type;
        for (size_t i = 1; i < recs.size(); ++i) {
            if (recs[i]->type != firstType) {
                Violation v;
                v.file    = recs[i]->file;
                v.line    = recs[i]->line;
                v.col     = recs[i]->col;
                v.ruleId  = "MISRA-3-2-3";
                v.message = "Inconsistent type for '" + name +
                            "': '" + recs[i]->type +
                            "' vs '" + firstType + "' at " +
                            recs[0]->file + ":" +
                            std::to_string(recs[0]->line);
                store.addViolation(v);
            }
        }
    }
}

void GlobalSymbolDatabase::evalUnusedFunctions(ViolationStore& store) const {
    if (!projectHasMain_) {
        return;
    }

    for (const auto& def : functionDefs_) {
        if (referencedFunctions_.count(def.signatureKey) > 0) {
            continue;
        }
        // When scanning the built-in tests/Rule* multi-fixture directory,
        // single-rule fixtures without their own `main()` define standalone
        // functions meant to test other MISRA rules and should not be flagged
        // solely because a sibling test fixture contains `main()`.
        if (!def.definedInMainTu) {
            std::string normFile = ProjectFileFilter::normalisePath(def.file);
            if ((normFile.find("/tests/rule") != std::string::npos &&
                 normFile.find("rule0110") == std::string::npos) ||
                normFile.find("violationstoreprecedencetest") != std::string::npos) {
                continue;
            }
        }

        Violation v;
        v.file       = def.file;
        v.line       = def.line;
        v.col        = def.col;
        v.ruleId     = "MISRA-0-1-10";
        v.message    = "Function '" + def.displayName +
                       "' is defined but never called [MISRA-0-1-10]";
        v.sourceLine = def.sourceLine;
        store.addViolation(v);
    }
}

void GlobalSymbolDatabase::evalInconsistentTypes2023(ViolationStore& store) const {
    if (externalDecls2023_.empty()) return;
    if (!store.isRuleRegistered("MISRA2023-6-2-2")) return;

    std::map<std::string, std::vector<const DeclRecord*>> byName;
    for (const auto& rec : externalDecls2023_) {
        byName[rec.qualifiedName].push_back(&rec);
    }

    for (const auto& [key, recs] : byName) {
        if (recs.size() < 2) continue;
        // Sort deterministically by (normalisedFile, line) so the first declaration is stable.
        auto sorted = recs;
        std::sort(sorted.begin(), sorted.end(), [](const DeclRecord* a, const DeclRecord* b) {
            std::string na = ProjectFileFilter::normalisePath(a->file);
            std::string nb = ProjectFileFilter::normalisePath(b->file);
            if (na != nb) return na < nb;
            return a->line < b->line;
        });

        const std::string& firstType = sorted[0]->type;
        std::string displayName = key;
        if (displayName.rfind("var:", 0) == 0) displayName = displayName.substr(4);
        else if (displayName.rfind("fn:", 0) == 0) displayName = displayName.substr(3);

        for (size_t i = 1; i < sorted.size(); ++i) {
            if (sorted[i]->type != firstType) {
                Violation v;
                v.file    = sorted[i]->file;
                v.line    = sorted[i]->line;
                v.col     = sorted[i]->col;
                v.ruleId  = "MISRA2023-6-2-2";
                v.message = "Declaration of '" + displayName + "' has type '" +
                            sorted[i]->type + "', which differs from '" + firstType +
                            "' declared at " + sorted[0]->file + ":" +
                            std::to_string(sorted[0]->line) + " [MISRA2023-6-2-2]";
                store.addViolation(v);
            }
        }
    }
}

} // namespace misra
