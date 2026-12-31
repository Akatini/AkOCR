#include "capture_shortcut.h"

#include <QtCore/qt_windows.h>

#include <utility>

namespace {

constexpr Qt::KeyboardModifiers shortcut_modifiers =
    Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier | Qt::MetaModifier;

bool is_modifier_key(unsigned int virtual_key) {
    return (virtual_key >= VK_LSHIFT && virtual_key <= VK_RMENU) || virtual_key == VK_LWIN || virtual_key == VK_RWIN;
}

Qt::KeyboardModifiers pressed_modifiers(const std::array<bool, 256> &pressed) {
    Qt::KeyboardModifiers modifiers;
    if (pressed[VK_LCONTROL] || pressed[VK_RCONTROL]) modifiers |= Qt::ControlModifier;
    if (pressed[VK_LMENU] || pressed[VK_RMENU]) modifiers |= Qt::AltModifier;
    if (pressed[VK_LSHIFT] || pressed[VK_RSHIFT]) modifiers |= Qt::ShiftModifier;
    if (pressed[VK_LWIN] || pressed[VK_RWIN]) modifiers |= Qt::MetaModifier;
    return modifiers;
}

unsigned int shortcut_virtual_key(Qt::Key key) {
    if (key >= Qt::Key_F1 && key <= Qt::Key_F12) {
        return VK_F1 + static_cast<unsigned int>(key - Qt::Key_F1);
    }
    return static_cast<unsigned int>(key);
}

} // namespace

CaptureShortcut CaptureShortcut::from_string(const QString &value) {
    const auto sequence = QKeySequence::fromString(value, QKeySequence::PortableText);
    if (sequence.count() == 1) {
        return {sequence[0]};
    }
    if (sequence.count() == 2 && sequence[1].keyboardModifiers() == Qt::NoModifier) {
        return {sequence[0], sequence[1].key()};
    }
    return {};
}

QString CaptureShortcut::to_string() const {
    const auto sequence = has_second_key() ? QKeySequence(first, QKeyCombination(second)) : QKeySequence(first);
    return sequence.toString(QKeySequence::PortableText);
}

QString CaptureShortcut::display_text() const {
    auto text = QKeySequence(first).toString(QKeySequence::NativeText);
    if (has_second_key()) {
        text += QStringLiteral("+") + QKeySequence(QKeyCombination(second)).toString(QKeySequence::NativeText);
    }
    return text;
}

bool CaptureShortcut::is_letter_or_digit(Qt::Key key) {
    return (key >= Qt::Key_A && key <= Qt::Key_Z) || (key >= Qt::Key_0 && key <= Qt::Key_9);
}

bool CaptureShortcut::is_valid() const {
    const auto key = first.key();
    const auto modifiers = first.keyboardModifiers();
    if (modifiers & ~shortcut_modifiers) {
        return false;
    }
    if (!has_second_key() && key >= Qt::Key_F1 && key <= Qt::Key_F12) {
        return true;
    }
    return modifiers != Qt::NoModifier && is_letter_or_digit(key) &&
        (!has_second_key() || (second != key && is_letter_or_digit(second)));
}

bool CaptureChordState::update(const CaptureShortcut &shortcut, unsigned int virtual_key, bool pressed) {
    const auto first = static_cast<unsigned int>(shortcut.first.key());
    const auto second = static_cast<unsigned int>(shortcut.second);
    const bool is_modifier = is_modifier_key(virtual_key);
    if (!shortcut.has_second_key() || first >= pressed_.size() || second >= pressed_.size() ||
        (!is_modifier && virtual_key != first && virtual_key != second) || pressed_[virtual_key] == pressed) {
        return false;
    }
    pressed_[virtual_key] = pressed;
    const bool matched = pressed_[first] && pressed_[second] &&
        pressed_modifiers(pressed_) == shortcut.first.keyboardModifiers();
    return !std::exchange(matched_, matched) && matched && pressed;
}

HoldShortcutState::Change HoldShortcutState::update(const CaptureShortcut &shortcut, unsigned int virtual_key, bool pressed) {
    if (!shortcut.is_valid() || virtual_key >= pressed_.size()) {
        return Change::none;
    }
    const auto first = shortcut_virtual_key(shortcut.first.key());
    const auto second = shortcut.has_second_key() ? shortcut_virtual_key(shortcut.second) : 0u;
    if (first >= pressed_.size() || second >= pressed_.size()) {
        return Change::none;
    }
    if (!is_modifier_key(virtual_key) && virtual_key != first && virtual_key != second) {
        return Change::none;
    }
    if (pressed_[virtual_key] == pressed) {
        return Change::none;
    }
    pressed_[virtual_key] = pressed;
    const bool matched = pressed_[first] && (!shortcut.has_second_key() || pressed_[second]) &&
        pressed_modifiers(pressed_) == shortcut.first.keyboardModifiers();
    if (matched == held_) {
        return Change::none;
    }
    held_ = matched;
    return held_ ? Change::started : Change::ended;
}

void HoldShortcutState::reset() {
    pressed_.fill(false);
    held_ = false;
}
