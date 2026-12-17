#include "capture_shortcut.h"

#include <QtCore/qt_windows.h>

#include <utility>

namespace {

constexpr Qt::KeyboardModifiers shortcut_modifiers =
    Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier | Qt::MetaModifier;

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
    const bool is_modifier = (virtual_key >= VK_LSHIFT && virtual_key <= VK_RMENU) ||
        virtual_key == VK_LWIN || virtual_key == VK_RWIN;
    if (!shortcut.has_second_key() || first >= pressed_.size() || second >= pressed_.size() ||
        (!is_modifier && virtual_key != first && virtual_key != second) || pressed_[virtual_key] == pressed) {
        return false;
    }
    pressed_[virtual_key] = pressed;
    Qt::KeyboardModifiers modifiers;
    if (pressed_[VK_LCONTROL] || pressed_[VK_RCONTROL]) modifiers |= Qt::ControlModifier;
    if (pressed_[VK_LMENU] || pressed_[VK_RMENU]) modifiers |= Qt::AltModifier;
    if (pressed_[VK_LSHIFT] || pressed_[VK_RSHIFT]) modifiers |= Qt::ShiftModifier;
    if (pressed_[VK_LWIN] || pressed_[VK_RWIN]) modifiers |= Qt::MetaModifier;
    const bool matched = pressed_[first] && pressed_[second] && modifiers == shortcut.first.keyboardModifiers();
    return !std::exchange(matched_, matched) && matched && pressed;
}
