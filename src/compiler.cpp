#include "compiler.h"

#include "error.h"

namespace hati {

int Compiler::emit(Op op, int x, int y, uint32_t cp) {
    int pc = static_cast<int>(prog_->code.size());
    if (pc >= kMaxProgramSize) throw CompileError("pattern too large to compile", CompileError::npos);
    Inst in;
    in.op = op;
    in.x = x;
    in.y = y;
    in.cp = cp;
    prog_->code.push_back(in);
    return pc;
}

int Compiler::here() const { return static_cast<int>(prog_->code.size()); }

void Compiler::patch_x(int at, int target) { prog_->code[at].x = target; }
void Compiler::patch_y(int at, int target) { prog_->code[at].y = target; }

void Compiler::compile(Program &out) {
    prog_ = &out;
    out.flags = flags_;
    out.num_captures = ast_.num_captures;
    out.group_names.assign(ast_.num_captures + 1, std::string());

    emit(Op::Save, 0);
    if (ast_.root >= 0) emit_node(ast_.root);
    emit(Op::Save, 1);
    emit(Op::Match);
    out.start = 0;
}

void Compiler::emit_node(int node) {
    if (++depth_ > kMaxParseDepth * 2) throw CompileError("expression too deeply nested", CompileError::npos);
    const Node &n = ast_.at(node);
    switch (n.kind) {
        case NodeKind::Empty:
            break;
        case NodeKind::Literal:
            emit_literal(n.cp);
            break;
        case NodeKind::Class: {
            /* Copy the AST class into the program's own class table so the
             * program is self-contained once the tree is discarded. */
            int cid = static_cast<int>(prog_->classes.size());
            prog_->classes.push_back(ast_.class_at(n.class_id));
            emit(Op::Class, cid);
            break;
        }
        case NodeKind::AnyChar:
            emit(Op::Any);
            break;
        case NodeKind::BeginText:
            emit(Op::Assert, A_BeginText);
            break;
        case NodeKind::EndText:
            emit(Op::Assert, A_EndText);
            break;
        case NodeKind::BeginLine:
            emit(Op::Assert, has_flag(flags_, F_Multiline) ? A_BeginLine : A_BeginText);
            break;
        case NodeKind::EndLine:
            emit(Op::Assert, has_flag(flags_, F_Multiline) ? A_EndLine : A_EndText);
            break;
        case NodeKind::WordBoundary:
            emit(Op::Assert, A_WordBoundary);
            break;
        case NodeKind::NoWordBound:
            emit(Op::Assert, A_NoWordBound);
            break;
        case NodeKind::Concat:
            emit_concat(node);
            break;
        case NodeKind::Alternate:
            emit_alternate(node);
            break;
        case NodeKind::Star:
            emit_star(node);
            break;
        case NodeKind::Plus:
            emit_plus(node);
            break;
        case NodeKind::Quest:
            emit_quest(node);
            break;
        case NodeKind::Repeat:
            emit_repeat(node);
            break;
        case NodeKind::Capture:
            emit_capture(node);
            break;
        case NodeKind::Group:
            emit_node(n.sub);
            break;
        case NodeKind::Backref:
            emit(Op::Backref, n.cap_index);
            prog_->needs_backtrack = true;
            break;
        case NodeKind::Look:
            emit_look(node);
            break;
    }
    depth_--;
}

void Compiler::emit_literal(uint32_t cp) {
    if (has_flag(flags_, F_IgnoreCase)) {
        /* Case-insensitive: lower to a two-element class so either case runs
         * through the same fast Class path the matcher already has. */
        CharSet cs;
        cs.add(cp);
        cs.fold_case();
        cs.normalize();
        int cid = static_cast<int>(prog_->classes.size());
        prog_->classes.push_back(cs);
        emit(Op::Class, cid);
        return;
    }
    if (cp <= 0x7F) {
        emit(Op::Byte, 0, 0, cp);
    } else {
        emit(Op::Uchar, 0, 0, cp);
    }
}

void Compiler::emit_concat(int node) {
    const Node &n = ast_.at(node);
    for (int kid : n.kids) emit_node(kid);
}

void Compiler::emit_alternate(int node) {
    const Node &n = ast_.at(node);
    /* Chain of splits: split L(branch_i), L(next_split). */
    std::vector<int> jmp_ends;
    for (size_t i = 0; i < n.kids.size(); i++) {
        bool last = (i + 1 == n.kids.size());
        int split = -1;
        if (!last) split = emit(Op::Split);
        int branch_start = here();
        emit_node(n.kids[i]);
        if (!last) {
            int j = emit(Op::Jmp);
            jmp_ends.push_back(j);
            patch_x(split, branch_start);
            patch_y(split, here());
        }
    }
    for (int j : jmp_ends) patch_x(j, here());
}

void Compiler::emit_star(int node) {
    const Node &n = ast_.at(node);
    int split = emit(Op::Split);
    int body = here();
    emit_node(n.sub);
    emit(Op::Jmp, split);
    int after = here();
    if (n.greedy) {
        patch_x(split, body);
        patch_y(split, after);
    } else {
        patch_x(split, after);
        patch_y(split, body);
    }
}

void Compiler::emit_plus(int node) {
    const Node &n = ast_.at(node);
    int body = here();
    emit_node(n.sub);
    int split = emit(Op::Split);
    int after = here();
    if (n.greedy) {
        patch_x(split, body);
        patch_y(split, after);
    } else {
        patch_x(split, after);
        patch_y(split, body);
    }
}

void Compiler::emit_quest(int node) {
    const Node &n = ast_.at(node);
    int split = emit(Op::Split);
    int body = here();
    emit_node(n.sub);
    int after = here();
    if (n.greedy) {
        patch_x(split, body);
        patch_y(split, after);
    } else {
        patch_x(split, after);
        patch_y(split, body);
    }
}

void Compiler::emit_repeat(int node) {
    const Node &n = ast_.at(node);
    int lo = n.min;
    int hi = n.max;
    /* Mandatory copies. */
    for (int i = 0; i < lo; i++) emit_node(n.sub);
    if (hi < 0) {
        /* {lo,} — a star over one more copy. */
        int split = emit(Op::Split);
        int body = here();
        emit_node(n.sub);
        emit(Op::Jmp, split);
        int after = here();
        if (n.greedy) {
            patch_x(split, body);
            patch_y(split, after);
        } else {
            patch_x(split, after);
            patch_y(split, body);
        }
    } else {
        /* Optional copies, each guarded by its own split. */
        std::vector<int> splits;
        for (int i = lo; i < hi; i++) {
            int split = emit(Op::Split);
            splits.push_back(split);
            int body = here();
            emit_node(n.sub);
            if (n.greedy)
                patch_x(split, body);
            else
                patch_y(split, body);
        }
        int after = here();
        for (int split : splits) {
            if (n.greedy)
                patch_y(split, after);
            else
                patch_x(split, after);
        }
    }
}

void Compiler::emit_capture(int node) {
    const Node &n = ast_.at(node);
    emit(Op::Save, 2 * n.cap_index);
    emit_node(n.sub);
    emit(Op::Save, 2 * n.cap_index + 1);
    if (n.cap_index > 0) prog_->needs_captures = true;
    if (!n.name.empty() && n.cap_index < static_cast<int>(prog_->group_names.size()))
        prog_->group_names[n.cap_index] = n.name;
}

void Compiler::emit_look(int node) {
    const Node &n = ast_.at(node);
    /* Compile the look body as an independent sub-program. */
    std::shared_ptr<Program> sub(new Program());
    Compiler inner(ast_, flags_);
    inner.prog_ = sub.get();
    inner.emit(Op::Save, 0);
    inner.emit_node(n.sub);
    inner.emit(Op::Save, 1);
    inner.emit(Op::Match);
    sub->start = 0;
    sub->num_captures = ast_.num_captures;
    sub->flags = flags_;

    int idx = static_cast<int>(prog_->looks.size());
    prog_->looks.push_back(sub);
    int y = (n.ahead ? L_Ahead : 0) | (n.negate ? L_Negate : 0);
    emit(Op::Look, idx, y);
    prog_->needs_backtrack = true;
}

}  // namespace hati
