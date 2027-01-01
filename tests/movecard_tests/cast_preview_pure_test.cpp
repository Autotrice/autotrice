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
        spell.setCastMode(CastMode::Bestow);
        spell.setCastMode(CastMode::Prototype);
        EXPECT_EQ(overlay.faceBeforePreview(), QString());
        EXPECT_EQ(spell.getCastTaxOwed(), 2);
    }
    EXPECT_EQ(spell.getCastFromZone(), QStringLiteral("hand"));
    EXPECT_EQ(spell.getCastTaxOwed(), 0);
    EXPECT_EQ(spell.getActiveFace(), QString());
    EXPECT_FALSE(spell.castAs().mode == CastMode::Bestow);
    EXPECT_FALSE(spell.castAs().mode == CastMode::Prototype);
}

TEST(CastPreviewOverlay, KeptMarksStay)
{
    Server_Card spell(CardRef{QStringLiteral("Test Spell"), QString()}, 1, 0, 0);
    {
        CastPreviewOverlay overlay(nullptr, &spell);
        overlay.watchMarks();
        overlay.previewFace(QStringLiteral("Back Face"));
        spell.setCastMode(CastMode::Bestow);
        spell.setCastMode(CastMode::Prototype);
        overlay.keepBestowed();
        overlay.keepPrototyped();
        overlay.keepFace();
    }
    EXPECT_EQ(spell.getActiveFace(), QStringLiteral("Back Face"));
    // A spell has one mode: the later one wins.
    EXPECT_EQ(spell.castAs().mode, CastMode::Prototype);
}

TEST(CastPreviewOverlay, KeptBestowStays)
{
    Server_Card spell(CardRef{QStringLiteral("Test Spell"), QString()}, 1, 0, 0);
    {
        CastPreviewOverlay overlay(nullptr, &spell);
        overlay.watchMarks();
        spell.setCastMode(CastMode::Bestow);
        overlay.keepBestowed();
    }
    EXPECT_EQ(spell.castAs().mode, CastMode::Bestow);
}

TEST(CastPreviewOverlay, UnwatchedMarksAreLeftAlone)
{
    Server_Card spell(CardRef{QStringLiteral("Test Spell"), QString()}, 1, 0, 0);
    {
        CastPreviewOverlay overlay(nullptr, &spell);
        spell.setCastMode(CastMode::Bestow);
    }
    EXPECT_TRUE(spell.castAs().mode == CastMode::Bestow);
}
