#include "ast.h"

namespace hati {

int Ast::alloc(NodeKind kind) {
    int id = static_cast<int>(nodes_.size());
    nodes_.push_back(Node());
    nodes_[id].kind = kind;
    return id;
}

int Ast::add_class(const CharSet &cs) {
    int id = static_cast<int>(classes_.size());
    classes_.push_back(cs);
    return id;
}

}  // namespace hati
