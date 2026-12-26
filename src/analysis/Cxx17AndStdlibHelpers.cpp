#include "Cxx17AndStdlibHelpers.h"

#include "clang/AST/Attr.h"
#include "clang/AST/DeclTemplate.h"

using namespace clang;

namespace misra {
namespace analysis {

bool hasFallthroughAttr(const Stmt* stmt) {
    const auto* attrStmt = dyn_cast_or_null<AttributedStmt>(stmt);
    if (!attrStmt) return false;
    for (const Attr* attr : attrStmt->getAttrs()) {
        if (isa<FallThroughAttr>(attr)) {
            return true;
        }
    }
    return false;
}

bool hasMaybeUnusedAttr(const Decl* decl) {
    return decl && decl->hasAttr<UnusedAttr>();
}

bool hasNodiscardAttr(const Decl* decl) {
    return decl && decl->hasAttr<WarnUnusedResultAttr>();
}

bool isForwardingReference(const ParmVarDecl* param) {
    if (!param) return false;
    const auto* rvalRef = param->getType()->getAs<RValueReferenceType>();
    if (!rvalRef) return false;

    QualType pointee = rvalRef->getPointeeType();
    if (pointee.hasQualifiers()) return false;

    const auto* ttpt = pointee->getAs<TemplateTypeParmType>();
    if (!ttpt) return false;

    // Must belong to the parameter's own function template (depth matches).
    const auto* fn = dyn_cast_or_null<FunctionDecl>(param->getDeclContext());
    if (!fn) return false;
    const FunctionTemplateDecl* ftd = fn->getDescribedFunctionTemplate();
    if (!ftd) return false;

    const TemplateParameterList* tpl = ftd->getTemplateParameters();
    if (!tpl) return false;
    for (const NamedDecl* tp : *tpl) {
        if (const auto* ttp = dyn_cast<TemplateTypeParmDecl>(tp)) {
            if (ttp->getDepth() == ttpt->getDepth() &&
                ttp->getIndex() == ttpt->getIndex()) {
                return true;
            }
        }
    }
    return false;
}

bool isGlobalOrStdFunction(const FunctionDecl* fd) {
    if (!fd || isa<CXXMethodDecl>(fd)) return false;
    const DeclContext* dc = fd->getDeclContext();
    if (!dc) return false;
    dc = dc->getRedeclContext();
    if (dc->isTranslationUnit() || dc->isExternCContext()) {
        return true;
    }
    if (const auto* ns = dyn_cast<NamespaceDecl>(dc)) {
        if (ns->isStdNamespace()) return true;
        const DeclContext* parent = ns->getParent();
        while (parent && parent->isInlineNamespace()) {
            parent = parent->getParent();
        }
        if (const auto* parentNs = dyn_cast_or_null<NamespaceDecl>(parent)) {
            if (parentNs->isStdNamespace()) return true;
        }
    }
    return false;
}

StdNonReentrantFamily classifyConstReturnStdFunc(const FunctionDecl* fd) {
    if (!fd || !fd->getIdentifier() || !isGlobalOrStdFunction(fd)) {
        return StdNonReentrantFamily::None;
    }
    llvm::StringRef name = fd->getName();
    if (name == "localeconv") return StdNonReentrantFamily::Localeconv;
    if (name == "getenv")     return StdNonReentrantFamily::Getenv;
    if (name == "setlocale")  return StdNonReentrantFamily::Setlocale;
    if (name == "strerror")   return StdNonReentrantFamily::Strerror;
    return StdNonReentrantFamily::None;
}

StdNonReentrantFamily classifyNonReentrantStdFunc(const FunctionDecl* fd) {
    if (!fd || !fd->getIdentifier() || !isGlobalOrStdFunction(fd)) {
        return StdNonReentrantFamily::None;
    }
    llvm::StringRef name = fd->getName();
    if (name == "asctime" || name == "ctime")     return StdNonReentrantFamily::AsctimeCtime;
    if (name == "gmtime"  || name == "localtime") return StdNonReentrantFamily::GmtimeLocaltime;
    if (name == "localeconv")                     return StdNonReentrantFamily::Localeconv;
    if (name == "getenv")                         return StdNonReentrantFamily::Getenv;
    if (name == "setlocale")                      return StdNonReentrantFamily::Setlocale;
    if (name == "strerror")                       return StdNonReentrantFamily::Strerror;
    return StdNonReentrantFamily::None;
}

std::string nonReentrantFamilyName(StdNonReentrantFamily family) {
    switch (family) {
        case StdNonReentrantFamily::AsctimeCtime:    return "asctime/ctime";
        case StdNonReentrantFamily::GmtimeLocaltime: return "gmtime/localtime";
        case StdNonReentrantFamily::Localeconv:      return "localeconv";
        case StdNonReentrantFamily::Getenv:          return "getenv";
        case StdNonReentrantFamily::Setlocale:       return "setlocale";
        case StdNonReentrantFamily::Strerror:        return "strerror";
        case StdNonReentrantFamily::None:            return "";
    }
    return "";
}

bool isPointerPropagatingStdFunc(const FunctionDecl* fd) {
    if (!fd || !fd->getIdentifier() || !isGlobalOrStdFunction(fd)) {
        return false;
    }
    llvm::StringRef name = fd->getName();
    return name == "strchr"  ||
           name == "strrchr" ||
           name == "strstr"  ||
           name == "strpbrk" ||
           name == "memchr";
}

bool isRawOverlapCopyFunc(const FunctionDecl* fd) {
    if (!fd || !fd->getIdentifier() || !isGlobalOrStdFunction(fd)) {
        return false;
    }
    llvm::StringRef name = fd->getName();
    return name == "memcpy"  ||
           name == "strcpy"  ||
           name == "strncpy" ||
           name == "sprintf";
}

bool isPointerToConstQualified(QualType qt) {
    if (qt.isNull()) return false;
    QualType canon = qt.getCanonicalType();
    if (!canon->isPointerType()) return false;
    return canon->getPointeeType().isConstQualified();
}

} // namespace analysis
} // namespace misra
