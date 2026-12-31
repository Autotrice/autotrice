/** @file t8_279_static_abilities_small_single_effect_pieces_1_p1_test.cpp
 *  @brief Effect-hosted `MayLookAt$` statics (Gustha's Scepter, Lumbering Laundry): the look an Effect grants is read
 *         by the top-card statics compute, private to its controller, for the cards the Effect remembered or the
 *         face-down permanents it names. A hand reveal stays manual with its own reason.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_top_card_statics.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <utility>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::QuietRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"scepter", "Name:Test Scepter\nManaCost:0\nTypes:Artifact\n"
                "SVar:STLook:Mode$ Continuous | MayLookAt$ You | Affected$ Card.IsRemembered | AffectedZone$ Exile | "
                "Description$ You may look at it for as long as it remains exiled.\n"},
    {"laundry", "Name:Test Laundry\nManaCost:5\nTypes:Artifact Creature Golem\nPT:4/5\n"
                "SVar:MayLookFaceDown:Mode$ Continuous | Affected$ Creature.faceDown+YouDontCtrl | "
                "AffectedZone$ Battlefield | MayLookAt$ You | Description$ You may look at face-down creatures you "
                "don't control any time.\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Scepter", "main");
    deck.addCard("Test Laundry", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// The cardsfolder to read real scripts from: FORGE_CARDSFOLDER may be the folder itself or the forge-gui root.
QString cardsFolder()
{
    QString root = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (!root.isEmpty() && QFile::exists(root + QStringLiteral("/forge-gui/res/cardsfolder"))) {
        root += QStringLiteral("/forge-gui/res/cardsfolder");
    }
    return root;
}

class T8279EffectMayLookTest : public movecard_test::MoveCardTestBase<2, QuietRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame()
    {
        startSeatedGame({.deck = makeDeck()});
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// An Effect as the resolve makes it: hosted by @p host, controlled by @p controller, reading @p statics.
    EffectStatic
    effect(int controllerId, Server_Card *host, const QStringList &statics, Server_Card *remembered = nullptr)
    {
        EffectStatic record;
        record.controllerId = controllerId;
        record.sourcePlayerId = controllerId;
        record.sourceCard = host;
        record.sourceCardId = host->getId();
        record.sourceZoneChanges = host->getZoneChanges();
        record.statics = statics;
        if (remembered) {
            record.remembers = true;
            record.remembered.append(recordObject(remembered));
        }
        game->addEffectStatic(record);
        return record;
    }
};

TEST(EffectMayLookParser, ReadsAPrivateLookAndAHandRevealToEveryone)
{
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:Test Scepter\nTypes:Artifact\n"
                       "SVar:DBEffect:DB$ Effect | RememberObjects$ Remembered | StaticAbilities$ STLook | "
                       "Duration$ Permanent | ForgetOnMoved$ Exile\n"
                       "SVar:STLook:Mode$ Continuous | MayLookAt$ You | Affected$ Card.IsRemembered | "
                       "AffectedZone$ Exile\n"
                       "SVar:DBReveal:DB$ Effect | StaticAbilities$ STReveal | Duration$ Permanent\n"
                       "SVar:STReveal:Mode$ Continuous | AffectedZone$ Hand | Affected$ Card.OppOwn | "
                       "MayLookAt$ Player\n"));
    ASSERT_FALSE(script.faces.isEmpty());
    const rules::CardFace &face = script.faces.value(0);
    const auto specOf = [&face](const QString &svar) {
        return rules::EffectStaticSpec::parse(rules::ScriptAbility::parse(face.svars.value(svar)), face.svars);
    };
    const rules::EffectStaticSpec look = specOf(QStringLiteral("DBEffect"));
    EXPECT_TRUE(look.statics.contains(QStringLiteral("STLook")));
    EXPECT_TRUE(look.reasons.isEmpty()) << look.reasons.join(',').toStdString();
    // A hand shown to every player is read since #3221.
    const rules::EffectStaticSpec reveal = specOf(QStringLiteral("DBReveal"));
    EXPECT_TRUE(reveal.statics.contains(QStringLiteral("STReveal")));
    EXPECT_TRUE(reveal.reasons.isEmpty()) << reveal.reasons.join(',').toStdString();
}

TEST_F(T8279EffectMayLookTest, AnEffectLookAtRememberedExiledCardsIsPrivateToItsController)
{
    startGame();
    Server_Player *me = players[0];
    Server_Player *them = players[1];
    Server_Card *host = put(me, QStringLiteral("Test Scepter"));
    ASSERT_NE(host, nullptr);
    Server_Card *exiled = put(me, QStringLiteral("Test Bear"), ZoneNames::EXILE);
    ASSERT_NE(exiled, nullptr);
    exiled->setFaceDown(true);
    effect(me->getPlayerId(), host, {QStringLiteral("STLook")}, exiled);

    GameEventStorage ges;
    serverrules::applyTopCardStatics(game, ges);
    EXPECT_TRUE(exiled->mayLookFaceDown(me->getPlayerId()));
    EXPECT_FALSE(exiled->mayLookFaceDown(them->getPlayerId()));
}

TEST_F(T8279EffectMayLookTest, AnEffectLookAtFaceDownCreaturesYouDontControl)
{
    startGame();
    Server_Player *me = players[0];
    Server_Player *them = players[1];
    Server_Card *host = put(me, QStringLiteral("Test Laundry"));
    ASSERT_NE(host, nullptr);
    Server_Card *theirs = put(them, QStringLiteral("Test Bear"));
    ASSERT_NE(theirs, nullptr);
    theirs->setFaceDown(true);
    effect(me->getPlayerId(), host, {QStringLiteral("MayLookFaceDown")});

    GameEventStorage ges;
    serverrules::applyTopCardStatics(game, ges);
    EXPECT_TRUE(theirs->mayLookFaceDown(me->getPlayerId()));
    EXPECT_FALSE(theirs->mayLookFaceDown(them->getPlayerId()));
}

TEST(EffectMayLookParser, RealScriptsOfTheTwoCardsAreRead)
{
    const QString folder = cardsFolder();
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const std::pair<const char *, const char *> cards[] = {{"g/gusthas_scepter.txt", "STLook"},
                                                           {"l/lumbering_laundry.txt", "MayLookFaceDown"}};
    for (const auto &[rel, staticName] : cards) {
        QFile file(folder + QLatin1Char('/') + QLatin1String(rel));
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << rel;
        const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(file.readAll()));
        ASSERT_FALSE(script.faces.isEmpty()) << rel;
        const rules::CardFace &face = script.faces.value(0);
        ASSERT_TRUE(face.svars.contains(QString::fromLatin1(staticName))) << rel;
        const QString link = QStringLiteral("DB$ Effect | RememberObjects$ Remembered | StaticAbilities$ ") +
                             QString::fromLatin1(staticName);
        const rules::EffectStaticSpec spec =
            rules::EffectStaticSpec::parse(rules::ScriptAbility::parse(link), face.svars);
        EXPECT_TRUE(spec.reasons.isEmpty()) << rel << ": " << spec.reasons.join(',').toStdString();
    }
}

} // namespace
