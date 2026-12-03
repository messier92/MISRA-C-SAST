#include "Rule1101.h"

#include "clang/AST/ASTContext.h"
#include "clang/AST/Decl.h"
#include "clang/AST/DeclCXX.h"
#include "clang/ASTMatchers/ASTMatchers.h"
#include "clang/Basic/SourceManager.h"

#include <string>

using namespace clang;
using namespace clang::ast_matchers;

namespace misra {

namespace {

std::string accessSpecifierToTitle(AccessSpecifier access) {
    switch (access) {
        case AS_public:    return "Public";
        case AS_protected: return "Protected";
        default:           return "Non-private";
    }
}

std::string describeRecordKind(const CXXRecordDecl* rd) {
    return rd->isStruct() ? "struct" : "class";
}

std::string describeRecordName(const CXXRecordDecl* rd) {
    std::string name = rd->getNameAsString();
    return name.empty() ? "<anonymous>" : name;
}

} // namespace

Rule1101::Rule1101()
    : Rule("MISRA-11-0-1",
           "Member data in non-POD class types shall be private.") {}

void Rule1101::registerMatchers(MatchFinder& finder) {
    finder.addMatcher(cxxRecordDecl(isDefinition()).bind("record"), this);
}

void Rule1101::run(const MatchFinder::MatchResult& result) {
    const auto* rd = result.Nodes.getNodeAs<CXXRecordDecl>("record");
    if (!rd || !result.Context || !result.SourceManager) return;

    // Inspect only complete, explicit, non-union, non-lambda class/struct
    // definitions. Anonymous structs/unions are evaluated through their
    // enclosing class's IndirectFieldDecl entries so effective access reflects
    // the enclosing class's access specifier.
    if (!rd->isThisDeclarationADefinition()) return;
    if (rd->isImplicit() || rd->isLambda()) return;
    if (rd->isUnion() || rd->isAnonymousStructOrUnion()) return;
    if (rd->isInvalidDecl()) return;

    // Skip uninstantiated dependent class templates: POD classification depends
    // on template arguments and is evaluated accurately on concrete
    // ClassTemplateSpecializationDecl instantiations.
    if (rd->isDependentContext()) return;

    ASTContext& ctx = *result.Context;
    const SourceManager& sm = *result.SourceManager;
    setContext(&ctx);

    SourceLocation recordLoc = rd->getLocation();
    if (recordLoc.isInvalid()) {
        recordLoc = rd->getBeginLoc();
    }
    if (!Rule::isProjectLocation(recordLoc, sm, store_)) return;

    // Use Clang's standard-compliant POD check for the active C++ language
    // standard (C++98/03 POD via isCXX98PODType; C++11/14/17+ POD via
    // isCXX11PODType = trivial && standard-layout).
    QualType recordType = ctx.getRecordType(rd);
    if (recordType.isNull() || recordType.isPODType(ctx)) {
        return;
    }

    const std::string kindStr = describeRecordKind(rd);
    const std::string className = describeRecordName(rd);

    // 1. Check all explicit non-static data members (FieldDecl).
    //    `CXXRecordDecl::fields()` excludes member functions (CXXMethodDecl),
    //    static data members (VarDecl), typedefs, enums, and friend decls.
    for (const FieldDecl* field : rd->fields()) {
        if (!field || field->isImplicit() || field->isUnnamedBitfield()) {
            continue;
        }

        // Clang resolves both explicit access labels (public:/protected:/private:)
        // and implicit default access (`class` -> AS_private, `struct` -> AS_public).
        AccessSpecifier access = field->getAccess();
        if (access == AS_private || access == AS_none) {
            continue;
        }

        SourceLocation fieldLoc = field->getLocation();
        if (fieldLoc.isInvalid()) {
            fieldLoc = field->getBeginLoc();
        }
        if (!Rule::isProjectLocation(fieldLoc, sm, store_)) {
            continue;
        }

        std::string fieldName = field->getNameAsString();
        std::string msg = accessSpecifierToTitle(access) +
                          " data member '" + fieldName +
                          "' in non-POD " + kindStr + " '" + className +
                          "' shall be private [MISRA-11-0-1]";
        report(fieldLoc, msg);
    }

    // 2. Check members of anonymous structs/unions declared inside this non-POD
    //    class via IndirectFieldDecl, which carries the enclosing class's
    //    effective access specifier.
    for (const Decl* decl : rd->decls()) {
        const auto* ifd = llvm::dyn_cast<IndirectFieldDecl>(decl);
        if (!ifd) continue;

        AccessSpecifier access = ifd->getAccess();
        if (access == AS_private || access == AS_none) {
            continue;
        }

        const FieldDecl* anonField = ifd->getAnonField();
        if (!anonField || anonField->isUnnamedBitfield()) {
            continue;
        }

        SourceLocation fieldLoc = anonField->getLocation();
        if (fieldLoc.isInvalid()) {
            fieldLoc = ifd->getLocation();
        }
        if (!Rule::isProjectLocation(fieldLoc, sm, store_)) {
            continue;
        }

        std::string fieldName = anonField->getNameAsString();
        std::string msg = accessSpecifierToTitle(access) +
                          " data member '" + fieldName +
                          "' in non-POD " + kindStr + " '" + className +
                          "' shall be private [MISRA-11-0-1]";
        report(fieldLoc, msg);
    }
}

} // namespace misra
