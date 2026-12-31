#pragma once

#include <QKeySequence>
#include <QString>

#include <array>

struct CaptureShortcut {
    QKeyCombination first;
    Qt::Key second = Qt::Key_unknown;

    static CaptureShortcut from_string(const QString &value);
    QString to_string() const;
    QString display_text() const;
    bool is_valid() const;
    bool has_second_key() const { return second != Qt::Key_unknown; }

    static bool is_letter_or_digit(Qt::Key key);
};

class CaptureChordState {
public:
    bool update(const CaptureShortcut &shortcut, unsigned int virtual_key, bool pressed);

private:
    std::array<bool, 256> pressed_{};
    bool matched_ = false;
};

class HoldShortcutState {
public:
    enum class Change { none, started, ended };

    Change update(const CaptureShortcut &shortcut, unsigned int virtual_key, bool pressed);
    void reset();
    bool held() const { return held_; }

private:
    std::array<bool, 256> pressed_{};
    bool held_ = false;
};
