#pragma once
// Editable scene state and undo history. No windowing code, so it can be tested and reused headless.
#include "bwgf/modifiers.hpp"
#include <deque>

namespace bwgf {

struct Document {
    HalfEdgeMesh base;
    glm::mat4 transform{1.0f};
    ModifierStack stack;

    HalfEdgeMesh Evaluate() const { return stack.Evaluate(base); }

    // The finished model: modifiers and object transform applied.
    HalfEdgeMesh Baked() const {
        HalfEdgeMesh m = Evaluate();
        m.Transform(transform);
        return m;
    }

    // Bakes modifiers 0..index into the base mesh and removes them from the stack.
    void ApplyThrough(size_t index) {
        for (size_t i = 0; i <= index && !stack.modifiers.empty(); ++i) {
            if (stack.modifiers.front()->enabled) base = stack.modifiers.front()->Apply(base);
            stack.modifiers.erase(stack.modifiers.begin());
        }
    }
};

class History {
public:
    explicit History(Document initial = {}, size_t limit = 64) : current_(std::move(initial)), limit_(limit) {}

    // Records `doc` as the new current state.
    void Commit(const Document& doc) {
        undo_.push_back(std::move(current_));
        if (undo_.size() > limit_) undo_.pop_front();
        current_ = doc;
        redo_.clear();
    }
    bool Undo(Document& doc) { return Step(undo_, redo_, doc); }
    bool Redo(Document& doc) { return Step(redo_, undo_, doc); }
    bool CanUndo() const { return !undo_.empty(); }
    bool CanRedo() const { return !redo_.empty(); }

private:
    bool Step(std::deque<Document>& from, std::deque<Document>& to, Document& doc) {
        if (from.empty()) return false;
        to.push_back(std::move(current_));
        current_ = std::move(from.back());
        from.pop_back();
        doc = current_;
        return true;
    }
    Document current_;
    std::deque<Document> undo_, redo_;
    size_t limit_;
};

} // namespace bwgf
