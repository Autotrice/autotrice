// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// A CastPreviewOverlay exposes previewed cast metadata through read-only accessors without mutating Server_Card.
#include "game/server_card.h"
#include "game/server_cast_preview.h"

#include <gtest/gtest.h>
#include <libcockatrice/utility/card_ref.h>

class RNG_Abstract;
// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

TEST(CastPreviewOverlay, PreviewNeverMutatesLiveCard)
{
    Server_Card spell(CardRef{QStringLiteral("Test Spell"), QString()}, 1, 0, 0);
    spell.setCastInfo(QStringLiteral("hand"), 0);
    const Server_Card &live = spell;
    {
        CastPreviewOverlay overlay(&live);
        EXPECT_FALSE(CastPreviewOverlay::isOverlaid(&live));
        overlay.previewCastInfo(QStringLiteral("command"), 2);
        overlay.previewFace(QStringLiteral("Back Face"));
        overlay.previewBestowed();
        EXPECT_TRUE(CastPreviewOverlay::isOverlaid(&live));
        EXPECT_EQ(CastPreviewOverlay::castFromZoneOf(&live), QStringLiteral("command"));
        EXPECT_EQ(CastPreviewOverlay::castTaxOwedOf(&live), 2);
        EXPECT_EQ(CastPreviewOverlay::activeFaceOf(&live), QStringLiteral("Back Face"));
        EXPECT_EQ(CastPreviewOverlay::castModeOf(&live), CastMode::Bestow);
        EXPECT_EQ(overlay.faceBeforePreview(), QString());

        overlay.previewPrototyped();
        EXPECT_EQ(CastPreviewOverlay::castModeOf(&live), CastMode::Prototype);

        // Live card state stays completely untouched during preview.
        EXPECT_EQ(live.getCastFromZone(), QStringLiteral("hand"));
        EXPECT_EQ(live.getCastTaxOwed(), 0);
        EXPECT_EQ(live.getActiveFace(), QString());
        EXPECT_EQ(live.castAs().mode, CastMode::Normal);
    }
    EXPECT_FALSE(CastPreviewOverlay::isOverlaid(&live));
    EXPECT_EQ(CastPreviewOverlay::castFromZoneOf(&live), QStringLiteral("hand"));
    EXPECT_EQ(CastPreviewOverlay::castTaxOwedOf(&live), 0);
    EXPECT_EQ(CastPreviewOverlay::activeFaceOf(&live), QString());
    EXPECT_EQ(CastPreviewOverlay::castModeOf(&live), CastMode::Normal);
}

TEST(CastPreviewOverlay, NestedOverlaysShadowAndRestoreCleanly)
{
    Server_Card spell(CardRef{QStringLiteral("Test Spell"), QString()}, 1, 0, 0);
    spell.setCastInfo(QStringLiteral("hand"), 0);
    CastPreviewOverlay::State initial;
    initial.castFromZone = QStringLiteral("command");
    initial.castTaxOwed = 2;
    initial.activeFace = QStringLiteral("Front Face");
    const CastPreviewOverlay::State copied = initial;
    ASSERT_TRUE(copied.hasOverride());
    {
        CastPreviewOverlay outer(&spell, copied);
        EXPECT_EQ(CastPreviewOverlay::castFromZoneOf(&spell), QStringLiteral("command"));
        EXPECT_EQ(CastPreviewOverlay::castTaxOwedOf(&spell), 2);
        EXPECT_EQ(CastPreviewOverlay::activeFaceOf(&spell), QStringLiteral("Front Face"));
        {
            CastPreviewOverlay inner(&spell);
            inner.previewFace(QStringLiteral("Back Face"));
            inner.previewBestowed();
            EXPECT_EQ(inner.faceBeforePreview(), QStringLiteral("Front Face"));
            EXPECT_EQ(CastPreviewOverlay::castFromZoneOf(&spell), QStringLiteral("command"));
            EXPECT_EQ(CastPreviewOverlay::castTaxOwedOf(&spell), 2);
            EXPECT_EQ(CastPreviewOverlay::activeFaceOf(&spell), QStringLiteral("Back Face"));
            EXPECT_EQ(CastPreviewOverlay::castModeOf(&spell), CastMode::Bestow);
        }
        EXPECT_EQ(CastPreviewOverlay::activeFaceOf(&spell), QStringLiteral("Front Face"));
        EXPECT_EQ(CastPreviewOverlay::castModeOf(&spell), CastMode::Normal);
        EXPECT_EQ(CastPreviewOverlay::castFromZoneOf(&spell), QStringLiteral("command"));
        EXPECT_EQ(CastPreviewOverlay::castTaxOwedOf(&spell), 2);
    }
    EXPECT_EQ(spell.getCastFromZone(), QStringLiteral("hand"));
    EXPECT_EQ(spell.getCastTaxOwed(), 0);
    EXPECT_EQ(spell.getActiveFace(), QString());
    EXPECT_EQ(spell.castAs().mode, CastMode::Normal);
}

TEST(CastPreviewOverlay, EmptyOverlayDoesNotMarkCardOverlaid)
{
    Server_Card spell(CardRef{QStringLiteral("Test Spell"), QString()}, 1, 0, 0);
    CastPreviewOverlay overlay(&spell);
    EXPECT_FALSE(overlay.hasActiveOverride());
    EXPECT_FALSE(CastPreviewOverlay::isOverlaid(&spell));
    EXPECT_EQ(CastPreviewOverlay::castModeOf(&spell), CastMode::Normal);
}
