// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Saga chapters, offered by the server when a lore counter reaches them (SAGA-S2). Rules half: which chapters a
// lore total reaches, and what each offered token runs.

#include "chapter.h"

namespace rules
{

QList<int> chaptersReached(int oldLore, int newLore, int chapterCount)
{
    QList<int> reached;
    if (newLore <= oldLore || chapterCount <= 0) {
        return reached;
    }
    for (int chapter = qMax(oldLore, 0); chapter < newLore && chapter < chapterCount; ++chapter) {
        reached.append(chapter);
    }
    return reached;
}

QString sagaOfferLink(const CardFace &face, int offeredIndex, ScriptAbility *out)
{
    if (offeredIndex == kLoreOffer || offeredIndex == kReadAheadOffer) {
        *out = ScriptAbility::parse(QStringLiteral("DB$ PutCounter | Defined$ Self | CounterType$ LORE | CounterNum$ 1"));
        return {};
    }
    const SagaSpec spec = SagaSpec::parse(face);
    const int chapter = offeredIndex - kChapterOfferBase;
    if (!spec.isSupported() || chapter < 0 || chapter >= spec.chapterCount) {
        return QStringLiteral("this chapter is no longer on the card; move it away");
    }
    const QString svar = spec.chapterSVars.value(chapter);
    if (!face.svars.contains(svar)) {
        return QStringLiteral("this chapter's effect (%1) is missing from the card").arg(svar);
    }
    *out = ScriptAbility::parse(face.svars.value(svar));
    return {};
}

bool isFinalChapterOffer(const CardFace &face, int offeredIndex)
{
    if (offeredIndex < kChapterOfferBase) {
        return false;
    }
    const SagaSpec spec = SagaSpec::parse(face);
    return spec.isSupported() && offeredIndex - kChapterOfferBase == spec.chapterCount - 1;
}

QString chapterText(const CardFace &face, const SagaSpec &spec, int chapter, const QString &name)
{
    static const char *const numerals[] = {"I",  "II", "III", "IV", "V",  "VI", "VII", "VIII", "IX", "X",
                                           "XI", "XII", "XIII", "XIV", "XV"};
    const QString numeral = chapter >= 0 && chapter < 15 ? QString::fromLatin1(numerals[chapter])
                                                         : QString::number(chapter + 1);
    QString description;
    if (chapter >= 0 && chapter < spec.chapterSVars.size()) {
        const ScriptAbility link = ScriptAbility::parse(face.svars.value(spec.chapterSVars[chapter]));
        description = link.param(QStringLiteral("SpellDescription")).trimmed();
        description.replace(QLatin1String("CARDNAME"), name);
        description.replace(QLatin1String("NICKNAME"), name);
    }
    return description.isEmpty() ? QStringLiteral("Chapter %1.").arg(numeral)
                                 : QStringLiteral("Chapter %1: %2").arg(numeral, description);
}

} // namespace rules
