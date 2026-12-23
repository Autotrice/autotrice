// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "keyword_automation.h"

#include "card_script.h"
#include "script_support.h"

#include <QHash>
#include <QSet>

namespace rules
{

namespace
{

using K = KeywordKind;

QList<KeywordAutomation> buildTable()
{
    QList<KeywordAutomation> t;
    const auto add = [&](const char *family, K kind, const char *hint = "") {
        t.append({QString::fromLatin1(family), kind, QString::fromLatin1(hint)});
    };
    // Manual: a parser recognises the line, the server does not run it (keyword-audit.txt MISSING).
    add("Bushido", K::Manual, "add +N/+N when it blocks or is blocked");
    add("Bloodthirst", K::Manual, "add the counters when it enters");
    add("Annihilator", K::Manual, "make the defending player sacrifice permanents when it attacks");
    add("Firebending", K::Manual, "add the red mana when it attacks and keep it until end of combat");
    add("Soulshift", K::Manual, "return a Spirit card from your graveyard when it dies");
    add("Umbra armor", K::Manual, "destroy the Aura instead of the creature");
    add("MustBeBlockedBy", K::Manual, "make the right creatures block it");
    add("Prevent all damage that would be dealt to CARDNAME.", K::Manual, "undo the damage the server deals to it");
    add("Prevent all combat damage that would be dealt to CARDNAME.", K::Manual,
        "undo the combat damage the server deals to it");
    add("Prevent all combat damage that would be dealt to and dealt by CARDNAME.", K::Manual,
        "undo the combat damage the server deals to or from it");
    // Partly: part of it runs (audit PARTLY).
    add("Infect", K::Partly, "put its damage to creatures on as -1/-1 counters by hand");
    add("Wither", K::Partly, "put its damage to creatures on as -1/-1 counters by hand");
    add("Delve", K::Partly, "work out the cost reduction and pay by hand");
    add("Improvise", K::Partly, "work out the cost reduction and pay by hand");
    add("Emerge", K::Partly, "work out the cost reduction and pay by hand");
    add("Level up", K::Partly, "pay the level up cost and add the level counter by hand");
    add("Banding", K::Partly, "form the band and assign the combat damage by hand");
    add("Companion", K::Partly, "pay {3} and move it to your hand by hand");
    add("Storied", K::Partly, "remember the story yourself once fewer than three are on the board");
    add("Bargain", K::Partly, "sacrifice the artifact, enchantment or token while casting");
    // Ignored: deck building only (audit DECKONLY).
    for (const char *family : {"Partner", "Choose a Background", "Doctor's companion", "DeckLimit",
                               "A deck can have any number of cards named CARDNAME.", "CARDNAME can be your commander.",
                               "Your minimum deck size is reduced by five.", "Your starting hand size is five.",
                               "Your deck can't have basic land cards.",
                               "Remove CARDNAME from your deck before playing if you're not playing for ante."}) {
        add(family, K::Ignored);
    }
    // Read (audit WORKS).
    for (const char *family : {"Flying",         "Trample",       "Vigilance",     "Haste",        "Flash",
                               "Reach",          "Menace",        "First Strike",  "Lifelink",     "Deathtouch",
                               "Defender",       "Chapter",       "Double Strike", "Indestructible", "Hexproof",
                               "Changeling",     "Fear",          "Shadow",        "Shroud",       "Horsemanship",
                               "Intimidate",     "Skulk",         "Gift",          "Renown",       "Phasing",
                               "Read ahead",     "ETBReplacement", "Protection",    "Toxic",        "Living Weapon"}) {
        add(family, K::Read);
    }
    return t;
}

QString readableName(const QString &family, const QString &faceName)
{
    static const QHash<QString, QString> internal = {
        {QStringLiteral("AlternateAdditionalCost"), QStringLiteral("An alternative additional cost")},
        {QStringLiteral("MayEffectFromOpeningHand"), QStringLiteral("The opening-hand effect")},
        {QStringLiteral("MayEffectFromOpeningDeck"), QStringLiteral("The opening-deck effect")},
        {QStringLiteral("StickerSheet"), QStringLiteral("Stickers")},
        {QStringLiteral("MayFlashCost"), QStringLiteral("Flash for a cost")},
        {QStringLiteral("MayFlashSac"), QStringLiteral("Flash with a sacrifice")},
    };
    const auto it = internal.constFind(family);
    if (it != internal.constEnd()) {
        return *it;
    }
    QString name = family;
    name.replace(QStringLiteral("CARDNAME"), faceName);
    return name;
}

const KeywordAutomation *findRow(const QString &family)
{
    static const QHash<QString, KeywordAutomation> index = [] {
        QHash<QString, KeywordAutomation> h;
        for (const KeywordAutomation &row : keywordAutomationTable()) {
            h.insert(row.family, row);
        }
        return h;
    }();
    auto it = index.constFind(family);
    if (it == index.constEnd()) {
        // A line without a colon carries its argument after a space: `MustBeBlockedBy Creature.Dalek`.
        const qsizetype space = family.indexOf(QLatin1Char(' '));
        if (space > 0) {
            it = index.constFind(family.left(space));
        }
    }
    return it == index.constEnd() ? nullptr : &*it;
}

} // namespace

const QList<KeywordAutomation> &keywordAutomationTable()
{
    static const QList<KeywordAutomation> table = buildTable();
    return table;
}

const QList<StillManualNote> &stillManualNotes()
{
    // Empty on purpose. Each entry must be checked against the card script and the server code first: a note that
    // is wrong tells a player to do by hand what the server already does.
    static const QList<StillManualNote> notes;
    return notes;
}

QList<KeywordGap> keywordGaps(const CardFace &face, const FaceSupport &support, const QList<StillManualNote> &notes)
{
    QList<KeywordGap> gaps;
    QSet<QString> seen;
    for (const KeywordSupport &line : support.keywordLines) {
        if (seen.contains(line.family)) {
            continue;
        }
        const KeywordAutomation *row = findRow(line.family);
        const QString name = readableName(line.family, face.name);
        QString code;
        QString sentence;
        if (row && row->kind == K::Manual) {
            code = QStringLiteral("manual:keyword");
            sentence = QStringLiteral("%1 is not automated: %2.").arg(name, row->hint);
        } else if (row && row->kind == K::Partly) {
            code = QStringLiteral("manual:partly");
            sentence = QStringLiteral("%1 is partly automated: %2.").arg(name, row->hint);
        } else if (row && row->kind == K::Ignored) {
            continue;
        } else if (line.recognised) {
            if (line.parsed) {
                continue;
            }
            code = QStringLiteral("manual:unread");
            sentence = QStringLiteral("%1 on this card can't be read by the server; play it by hand.").arg(name);
        } else if (row && row->kind == K::Read) {
            continue;
        } else {
            code = QStringLiteral("manual:unknown");
            sentence = QStringLiteral("%1 is not automated; play it by hand.").arg(name);
        }
        seen.insert(line.family);
        gaps.append({code, name, sentence});
    }
    for (const StillManualNote &note : notes) {
        if (note.faceName == face.name && !note.sentence.isEmpty()) {
            gaps.append({QStringLiteral("manual:note"), QString(), note.sentence});
        }
    }
    return gaps;
}

} // namespace rules
