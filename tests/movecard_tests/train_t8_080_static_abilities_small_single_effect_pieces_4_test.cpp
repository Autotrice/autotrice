/** @file train_t8_080_static_abilities_small_single_effect_pieces_4_test.cpp
 *  @brief T8-080 (4 of 4): the restriction pieces the server now enforces: `CantSacrifice` limited to an opponent's
 *         spell or ability, `CantCrew`, `CantPhaseIn` / `CantPhaseOut` and `CantTransform`. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_abilities.h"
#include "game/server_cant_actions.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_phasing.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/cant_action_static.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"vehicle", "Name:Test Vehicle\nManaCost:3\nTypes:Artifact Vehicle\nPT:0/0\n"},
    // Sigarda, Host of Herons: an opponent's spell or ability can't cause the controller to sacrifice.
    {"sac_guard", "Name:Test Sac Guard\nManaCost:3 W\nTypes:Enchantment\n"
                  "S:Mode$ CantSacrifice | ValidCard$ Card.YouCtrl | ValidCause$ SpellAbility.OppCtrl | "
                  "ForCost$ False\n"},
    // Revoke Privileges: the covered creature can't crew (or saddle).
    {"crew_lock", "Name:Test Crew Lock\nManaCost:1 W\nTypes:Enchantment\n"
                  "S:Mode$ CantAttack,CantBlock,CantCrew | ValidCard$ Creature.YouCtrl\n"},
    // Bound by Moonsilver: the covered creature can't transform.
    {"transform_lock", "Name:Test Transform Lock\nManaCost:1 W\nTypes:Enchantment\n"
                       "S:Mode$ CantAttack,CantBlock,CantTransform | ValidCard$ Creature.YouCtrl\n"},
    // Ertai's Familiar / Spatial Binding: the covered permanent can't phase out.
    {"phase_out_lock", "Name:Test Phase Out Lock\nManaCost:1 U\nTypes:Enchantment\n"
                       "S:Mode$ CantPhaseOut | ValidCard$ Creature.YouCtrl\n"},
    // Disciple of Caelus Nin / Teferi: the covered permanent can't phase in.
    {"phase_in_lock", "Name:Test Phase In Lock\nManaCost:1 U\nTypes:Enchantment\n"
                      "S:Mode$ CantPhaseIn | ValidCard$ Creature.YouCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        for (const char *name : {"Test Bear", "Test Vehicle", "Test Sac Guard", "Test Crew Lock", "Test Transform Lock",
                                 "Test Phase Out Lock", "Test Phase In Lock"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

rules::ScriptAbility line(const char *text)
{
    return rules::ScriptAbility::parse(QString::fromUtf8(text));
}

class RestrictionPiecesTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    /// Moves the first card called @p name from hand or library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            Server_CardZone *source = player->getZones().value(from);
            Server_CardZone *to = player->getZones().value(zone);
            const QList<Server_Card *> cards = source->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, source, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *moved : to->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }
};

} // namespace

// The parse side: every form in the slice is read now (no reason), so the cards leave the coverage dump.
TEST_F(RestrictionPiecesTest, ParserReadsTheFormsOfTheSlice)
{
    const rules::CantSacrificeStatic sac = rules::CantSacrificeStatic::parse(
        line("Mode$ CantSacrifice | ValidCard$ Card.YouCtrl | ValidCause$ SpellAbility.OppCtrl | ForCost$ False"));
    EXPECT_TRUE(sac.isSupported());
    EXPECT_TRUE(sac.causeOpponent);
    EXPECT_EQ(sac.cause, rules::CantSacrificeStatic::Cause::NotCost);

    const rules::CombatRestriction crew =
        rules::CombatRestriction::parse(line("Mode$ CantAttack,CantBlock,CantCrew | ValidCard$ Creature.EnchantedBy"));
    EXPECT_TRUE(crew.isSupported());
    EXPECT_TRUE(crew.manualModes.isEmpty()) << "the server enforces CantCrew";

    const rules::CombatRestriction transform = rules::CombatRestriction::parse(
        line("Mode$ CantAttack,CantBlock,CantTransform | ValidCard$ Creature.EnchantedBy"));
    EXPECT_TRUE(transform.isSupported());
    EXPECT_TRUE(transform.manualModes.isEmpty()) << "the server enforces CantTransform";

    EXPECT_TRUE(
        rules::CantPhaseStatic::parse(line("Mode$ CantPhaseIn | ValidCard$ Card.phasedOutPermanent")).isSupported());
    EXPECT_TRUE(
        rules::CantPhaseStatic::parse(line("Mode$ CantPhaseIn | ValidCard$ Card.phasedOutIsRemembered")).isSupported());
    EXPECT_TRUE(rules::CantPhaseStatic::parse(line("Mode$ CantPhaseOut | ValidCard$ Card.IsRemembered")).isSupported());
}

TEST_F(RestrictionPiecesTest, CantSacrificeOpponentCauseOnly)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_TRUE(serverrules::canSacrifice(bear, false, players[1]));
    put(players[0], "Test Sac Guard");
    EXPECT_FALSE(serverrules::canSacrifice(bear, false, players[1])) << "an opponent's spell or ability";
    EXPECT_TRUE(serverrules::canSacrifice(bear, false, players[0])) << "the controller's own cause is not stopped";
    EXPECT_FALSE(serverrules::canSacrifice(bear, false, nullptr)) << "an unknown cause is never allowed";
}

TEST_F(RestrictionPiecesTest, CantCrewRemovesTheCandidate)
{
    startGame();
    Server_Card *vehicle = put(players[0], "Test Vehicle");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(vehicle, nullptr);
    ASSERT_NE(bear, nullptr);
    QList<CrewCandidate> out;
    EXPECT_EQ(crewCandidates(players[0], server.library, vehicle, 1, out), QString());
    ASSERT_EQ(out.size(), 1);
    EXPECT_TRUE(serverrules::canCrew(bear));
    put(players[0], "Test Crew Lock");
    EXPECT_FALSE(serverrules::canCrew(bear));
    out.clear();
    EXPECT_FALSE(crewCandidates(players[0], server.library, vehicle, 1, out).isEmpty());
    EXPECT_TRUE(out.isEmpty());
}

TEST_F(RestrictionPiecesTest, CantTransformStopsTheChange)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_TRUE(serverrules::canTransform(bear));
    put(players[0], "Test Transform Lock");
    EXPECT_FALSE(serverrules::canTransform(bear));
}

TEST_F(RestrictionPiecesTest, CantPhaseOutKeepsTheCardPhasedIn)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_TRUE(serverrules::canPhaseOut(bear));
    put(players[0], "Test Phase Out Lock");
    EXPECT_FALSE(serverrules::canPhaseOut(bear));
}

TEST_F(RestrictionPiecesTest, CantPhaseInKeepsTheCardPhasedOut)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    bear->setPhasedOut(true, false);
    put(players[0], "Test Phase In Lock");
    EXPECT_FALSE(serverrules::canPhaseIn(bear));
    GameEventStorage ges;
    EXPECT_EQ(phasing::phaseInForPlayer(game, players[0], ges), 0) << "it stays phased out";
    EXPECT_TRUE(bear->getPhasedOut());
}
