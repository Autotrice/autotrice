// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_PROTECTION_SPEC_H
#define COCKATRICE_RULES_PROTECTION_SPEC_H

#include "valid_selector.h"

#include <QString>
#include <QStringList>

namespace rules
{

/**
 * KW-PROTECTION: one `Protection` keyword line, read as "protection from <quality>".
 *
 * Shapes: `Protection from black` (a colour word), `Protection from everything`, `Protection from each color`,
 * and `Protection:<ValidCard>[:<description>]` (`Protection:Artifact:artifacts`, `Protection:Card.Red`,
 * `Protection:Spell`). A line that is none of these is not present. The quality is read with ValidSelector, so a
 * quality the selector can't evaluate answers Unknown and the server leaves that case to the players.
 */
/// What a dynamic Protection quality reads from the permanent that holds it: its own colours (`Protection from
/// cardColors`) and the colours of the permanents its keyword's "you" controls (`colorsYouCtrl`).
struct ProtectionHolder
{
    bool colorsKnown = false;
    QStringList colors; ///< the holder's colours, full names ("White", ...)
    bool youColorsKnown = false;
    QStringList youColors; ///< the colours among the permanents "you" control
    bool commanderColorsKnown = false;
    bool noCommander = false; ///< no commander: the identity is undefined (CR 903.4f), so the quality gives nothing
    QStringList commanderColors; ///< the colours in the holder's controller's commanders' identity, full names
};

struct ProtectionSpec
{
    /// A quality that depends on the protected permanent, not only on the source (needs a ProtectionHolder).
    enum class Dynamic
    {
        None,
        OwnColors,            ///< `Protection from cardColors`: from each colour the holder has
        YouCtrlColors,        ///< `Protection from colorsYouCtrl` / `Protection:Card.ColorsYouCtrl:...`
        NotCommanderIdentity, ///< `Protection from NotCommanderColorID`: each colour outside the commanders' identity
    };
    Dynamic dynamic = Dynamic::None;

    bool present = false;
    bool everything = false; ///< protection from everything
    bool eachColor = false;  ///< protection from each color: any coloured source
    bool unreadable = false; ///< a Protection line parse() can't read (allIn only): matches() answers Unknown
    ValidSelector selector;  ///< the quality, for colour and ValidCard forms
    QString quality;         ///< the quality as written
    int playerId = -1;       ///< protection from everything this player controls (`Player.PlayerUID_<id>`)
    /// Trailing exceptions (`Protection:<quality>:<text>:<exception>[,<exception>]`): a source one of these
    /// matches is not stopped ("this effect doesn't remove ..."). Only the quality's protection is affected.
    QList<ValidSelector> exceptions;
    /// An exception names the card that grants the protection (`Card.CardUID_HostCardUID`). Only a check that knows
    /// the source is that card (`CardFacts::isSource`) can exempt it; targeting keeps the protection.
    bool hostException = false;
    /// A trailing `SBA` marker (Benevolent Blessing): the exceptions only keep what is already attached. Targeting,
    /// blocking, damage and attaching ignore them (protectedFrom drops them there).
    bool exceptionsAttachedOnly = false;
    /// An exception parse() can't read: a source the protection would stop answers Unknown (players resolve it).
    bool exceptionUnreadable = false;

    static ProtectionSpec parse(const QString &keyword);

    /// Whether protection from the quality applies to a source with these facts. Unknown when the selector or the
    /// source's facts can't answer.
    /// A dynamic quality answers from @p holder; without one it answers Unknown.
    [[nodiscard]] Match matches(const CardFacts &source, const ProtectionHolder *holder = nullptr) const;

    /// Every Protection line among @p keywords, parsed. A line parse() can't read is kept as an `unreadable` entry so
    /// callers answer Unknown (players resolve it) rather than treating the permanent as unprotected.
    static QList<ProtectionSpec> allIn(const QStringList &keywords);
    /// Whether any of @p keywords is a Protection line.
    static bool anyIn(const QStringList &keywords);
};

} // namespace rules

#endif
