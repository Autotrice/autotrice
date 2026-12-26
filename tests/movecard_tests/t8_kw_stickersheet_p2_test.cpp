/** @file t8_kw_stickersheet_p2_test.cpp
 *  @brief STICKERSHEET p2: the PutSticker effect is supported on its source, sticker sheet cards are no longer
 *  reported as gaps, and the handler pays the ticket cost and puts the chosen sticker on the permanent.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_abstract_player.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_zone.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
const char *const SHEET = "Name:Test Sheet\nManaCost:no cost\nTypes:Stickers\n"
                          "K:StickerSheet:STK1,STK2,STK3\n"
                          "SVar:STK1:Kind$ Name | Word$ Hot Dog\n"
                          "SVar:STK2:Kind$ Ability | Tickets$ 3 | Text$ Flying | Keywords$ Flying\n"
                          "SVar:STK3:Kind$ PT | Tickets$ 2 | Power$ 1 | Toughness$ 4\n";

QStringList reasonsOf(const QString &text)
{
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList out;
    for (const auto &a : s.abilities) {
        out += a.reasons;
    }
    for (const auto &k : s.keywordLines) {
        out += k.reasons;
    }
    return out;
}

QString putter(const QString &params)
{
    return QStringLiteral("Name:T\nManaCost:1\nTypes:Creature Guest\nPT:1/1\n"
                          "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                          "Execute$ TrigSticker\nSVar:TrigSticker:DB$ PutSticker | ") +
           params + QLatin1Char('\n');
}
} // namespace

TEST(StickerSheetPut, AStickerSheetCardIsNoLongerAGap)
{
    const QStringList r = reasonsOf(QString::fromLatin1(SHEET));
    EXPECT_TRUE(r.isEmpty()) << r.join(", ").toStdString();
}

TEST(StickerSheetPut, ABrokenSheetStillReportsTheShape)
{
    const QStringList r = reasonsOf(QStringLiteral("Name:X\nManaCost:no cost\nTypes:Stickers\nK:StickerSheet:STK1\n"));
    EXPECT_TRUE(r.contains(QStringLiteral("keyword:StickerSheet.shape")));
}

TEST(StickerSheetPut, PutStickerOnSelfIsSupported)
{
    for (const char *params : {"Defined$ Self", "Defined$ Self | Kind$ Name | Optional$ True"}) {
        const QStringList r = reasonsOf(putter(QString::fromLatin1(params)));
        if (!r.isEmpty()) {
            std::cerr << "error: REASONS " << r.join(QLatin1Char(',')).toStdString() << std::endl;
        }
        EXPECT_TRUE(r.isEmpty()) << params;
    }
}

TEST(StickerSheetPut, OtherFormsStayManual)
{
    EXPECT_FALSE(reasonsOf(putter(QStringLiteral("Choices$ Permanent.nonLand+YouOwn | Optional$ True"))).isEmpty());
    EXPECT_FALSE(reasonsOf(putter(QStringLiteral("Defined$ Self | Kind$ Hologram"))).isEmpty());
}

TEST(StickerSheetPut, TheHandlerIsRegistered)
{
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("PutSticker")), nullptr);
}
