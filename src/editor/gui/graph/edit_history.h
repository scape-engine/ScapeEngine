#ifndef EDIT_HISTORY_H
#define EDIT_HISTORY_H

#include <cstddef>
#include <deque>
#include <utility>

// Undo and redo for an editor that keeps its whole document as one value (a
// graph's JSON): a snapshot after each edit. Graphs are small, so whole
// copies beat undoing command by command
template <class Document>
class EditHistory {
public:
  // A document opened: nothing to undo or redo
  void Reset(const Document& now) {
    undo_.clear();
    redo_.clear();
    last_ = now;
  }

  // After edits: a step back to the last state, when this one differs
  void Record(const Document& now) {
    if (now == last_)
      return;
    undo_.push_back(std::move(last_));
    if (undo_.size() > kSteps)
      undo_.pop_front();
    redo_.clear();
    last_ = now;
  }

  bool CanUndo() const { return !undo_.empty(); }
  bool CanRedo() const { return !redo_.empty(); }

  // The state before the last edit (CanUndo first)
  const Document& Undo() { return Step(undo_, redo_); }
  // The state an undo left (CanRedo first)
  const Document& Redo() { return Step(redo_, undo_); }

private:
  static constexpr size_t kSteps = 100;

  const Document& Step(std::deque<Document>& from, std::deque<Document>& to) {
    to.push_back(std::move(last_));
    last_ = std::move(from.back());
    from.pop_back();
    return last_;
  }

  std::deque<Document> undo_;
  std::deque<Document> redo_;
  Document last_;
};

#endif  // EDIT_HISTORY_H
