#ifndef COCKATRICE_SERVER_PROSE_H
#define COCKATRICE_SERVER_PROSE_H

#include <QList>
#include <QString>
#include <QStringList>

/// A sentence the server tells a client, with a stable code and the values in it, so a client never matches the
/// English (docs/protocol-boundary.md, which lists every code and its template). Goes out as ServerInfo_Prose.
struct ServerProse
{
    QString code;     ///< `<area>.<condition>`, area one of mana, cost, restriction, cast
    QStringList args; ///< the template's %1, %2, ... in order
    QString text;     ///< the English sentence, as stock clients read it

    bool isEmpty() const
    {
        return text.isEmpty();
    }
    bool operator==(const ServerProse &other) const
    {
        return text == other.text;
    }
};

/// Fills %1, %2, ... of @p english with @p args in one pass (a value holding "%1" stays as it is).
inline ServerProse serverProse(const QString &code, const QString &english, const QStringList &args = {})
{
    QString text;
    for (int i = 0; i < english.size(); ++i) {
        const int number =
            english.at(i) == QLatin1Char('%') && i + 1 < english.size() ? english.at(i + 1).digitValue() : -1;
        if (number >= 1 && number <= args.size()) {
            text += args.at(number - 1);
            ++i;
        } else {
            text += english.at(i);
        }
    }
    return {code, args, text};
}

/// The sentences alone, for the older string fields.
inline QStringList texts(const QList<ServerProse> &lines)
{
    QStringList out;
    for (const ServerProse &line : lines) {
        out << line.text;
    }
    return out;
}

#endif
