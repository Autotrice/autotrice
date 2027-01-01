// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// #4657 D.4: leaving a CastPreviewOverlay puts the spell back, and only what was not kept.
#include "game/server_card.h"
#include "game/server_cast_preview.h"

#include <gtest/gtest.h>
#include <libcockatrice/utility/card_ref.h>

class RNG_Abstract;
// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

TEST(CastPreviewOverlay, PreviewIsUndoneOnExit)
{
    Server_Card spell(CardRef{QStringLiteral("Test Spell"), QString()}, 1, 0, 0);
    spell.setCastInfo(QStringLiteral("hand"), 0);
    {
        CastPreviewOverlay overlay(nullptr, &spell);
        overlay.watchMarks();
        overlay.previewCastInfo(QStringLiteral("command"), 2);
        overlay.previewFace(QStringLiteral("Back Face"));
        spell.setBestowed(true);
        spell.setPrototyped(true);
        EXPECT_EQ(overlay.faceBeforePreview(), QString());
        EXPECT_EQ(spell.getCastTaxOwed(), 2);
    }
    EXPECT_EQ(spell.getCastFromZone(), QStringLiteral("hand"));
    EXPECT_EQ(spell.getCastTaxOwed(), 0);
    EXPECT_EQ(spell.getActiveFace(), QString());
    EXPECT_FALSE(spell.isBestowed());
    EXPECT_FALSE(spell.isPrototyped());
}

TEST(CastPreviewOverlay, KeptMarksStay)
{
    Server_Card spell(CardRef{QStringLiteral("Test Spell"), QString()}, 1, 0, 0);
    {
        CastPreviewOverlay overlay(nullptr, &spell);
        overlay.watchMarks();
        overlay.previewFace(QStringLiteral("Back Face"));
        spell.setBestowed(true);
        spell.setPrototyped(true);
        overlay.keepBestowed();
        overlay.keepPrototyped();
        overlay.keepFace();
    }
    EXPECT_EQ(spell.getActiveFace(), QStringLiteral("Back Face"));
    EXPECT_TRUE(spell.isBestowed());
    EXPECT_TRUE(spell.isPrototyped());
}

TEST(CastPreviewOverlay, UnwatchedMarksAreLeftAlone)
{
    Server_Card spell(CardRef{QStringLiteral("Test Spell"), QString()}, 1, 0, 0);
    {
        CastPreviewOverlay overlay(nullptr, &spell);
        spell.setBestowed(true);
    }
    EXPECT_TRUE(spell.isBestowed());
}
