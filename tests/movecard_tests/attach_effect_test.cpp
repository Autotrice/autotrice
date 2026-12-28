/** @file attach_effect_test.cpp
 *  @brief Tests for resolving an Aura spell (ATT-S2): it enters the battlefield attached to its target, undo
 *         returns it to the stack, and Curses and other attaches stay manual. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/server_arrow.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is defined by the grouped suite's main; this test only assigns it.

namespace
{

class LowestRng : public RNG_Abstract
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

const char *kAura = "Name:Test Aura\nManaCost:1 W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                    "A:SP$ Attach | Cost$ 1 W | ValidTgts$ Creature.OppCtrl | AILogic$ Pump\n";
const char *kCurse = "Name:Test Curse\nManaCost:1 B\nTypes:Enchantment Aura Curse\nK:Enchant:Player\n"
                     "A:SP$ Attach | Cost$ 1 B | ValidTgts$ Player | AILogic$ Curse | IsCurse$ True\n";
const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Aura", "Test Curse", "Test Bear", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AttachEffectTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("aura", kAura);
        server.library.addScript("curse", kCurse);
        server.library.addScript("bear", kBear);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        for (int i = 0; i < 3; ++i) {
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
                          .maxPlayers = 3,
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
        for (int i = 0; i < 3; ++i) {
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

    /// Moves the first card called @p name from the library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Server_CardZone *zone(Server_Player *p, const char *name)
    {
        return p->getZones().value(name);
    }

    const rules::CardFace &face(const QString &name) const
    {
        const auto lookup = server.library.find(name);
        EXPECT_TRUE(lookup);
        return lookup.script->faces[lookup.face];
    }
};

TEST_F(AttachEffectTest, RegisteredAndSupported)
{
    EXPECT_NE(rules::EffectRegistry::instance().find(QStringLiteral("Attach")), nullptr);
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("Attach")), nullptr);
    EXPECT_TRUE(rules::checkAbilityLink(rules::ScriptAbility::parse("SP$ Attach | ValidTgts$ Creature | AILogic$ Pump"))
                    .isEmpty());
    EXPECT_TRUE(rules::checkSupport(face("Test Aura")).abilities.first().supported);
}

TEST_F(AttachEffectTest, ManualCasesStayManualWithAReason)
{
    // IsCurse$ and a zone other than the battlefield are not automated. A plain player target is since
    // CURSE-ATTACH (aura_enchant_only_test), so it no longer adds attach:player.
    EXPECT_EQ(rules::checkAbilityLink(rules::ScriptAbility::parse("SP$ Attach | ValidTgts$ Player | IsCurse$ True")),
              QStringList{QStringLiteral("attach:curse")});
    // An activated attach is automated since ATT-S3 (equip_effect_test); a sub-ability since ATTACH-NONSPELL.
    EXPECT_TRUE(rules::checkAbilityLink(rules::ScriptAbility::parse("AB$ Attach | Cost$ 2 | ValidTgts$ Creature"))
                    .isEmpty());
    EXPECT_TRUE(rules::checkAbilityLink(rules::ScriptAbility::parse("DB$ Attach | ValidTgts$ Creature")).isEmpty());
    EXPECT_FALSE(
        rules::checkAbilityLink(rules::ScriptAbility::parse("SP$ Attach | ValidTgts$ Creature.inZoneGraveyard"))
            .isEmpty());
    EXPECT_FALSE(rules::checkSupport(face("Test Curse")).abilities.first().supported);
}

TEST_F(AttachEffectTest, ASelfHostWithoutAnotherObjectStaysManual)
{
    // ATTACH-SELF (#2285): the host is Self and Object$ is absent (the handler defaults it to Self) or Self, so the
    // same permanent would be attached to itself; the handler can only refuse that.
    EXPECT_EQ(rules::checkAbilityLink(rules::ScriptAbility::parse("DB$ Attach | Defined$ Self")),
              QStringList{QStringLiteral("defined:Attach.Self")});
    EXPECT_FALSE(
        rules::checkAbilityLink(rules::ScriptAbility::parse("DB$ Attach | Defined$ Self | Object$ Self")).isEmpty());
    EXPECT_FALSE(
        rules::checkAbilityLink(rules::ScriptAbility::parse("AB$ Attach | Cost$ 2 | Defined$ Self")).isEmpty());
    // Object$ naming another card still attaches it to the Self host.
    EXPECT_TRUE(rules::checkAbilityLink(
                    rules::ScriptAbility::parse("DB$ Attach | Defined$ Self | Object$ Valid Creature.YouCtrl"))
                    .isEmpty());
    EXPECT_TRUE(
        rules::checkAbilityLink(rules::ScriptAbility::parse("DB$ Attach | Defined$ Self | Object$ Valid Equipment"))
            .isEmpty());
    // A target as the object names the host's target, not the host itself, and Choices$ picks the host.
    EXPECT_TRUE(rules::checkAbilityLink(
                    rules::ScriptAbility::parse("DB$ Attach | ValidTgts$ Equipment | Object$ Targeted | Defined$ Self"))
                    .isEmpty());
    EXPECT_TRUE(
        rules::checkAbilityLink(rules::ScriptAbility::parse("DB$ Attach | Choices$ Equipment.YouCtrl | Defined$ Self"))
            .isEmpty());
}

TEST_F(AttachEffectTest, ResolvingAnAuraAttachesIt)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Aura", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(aura, nullptr);
    const int auraId = aura->getId();
    ASSERT_EQ(arrow(players[0], aura, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], aura), Response::RespOk);

    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
    Server_Card *onTable = zone(players[0], ZoneNames::TABLE)->getCard(auraId);
    ASSERT_NE(onTable, nullptr);
    EXPECT_EQ(onTable->getParentCard(), bear);
    EXPECT_TRUE(bear->getAttachedCards().contains(onTable));

    // Undo detaches it and puts it back on the stack.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(auraId), nullptr);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().first()->getName(), QStringLiteral("Test Aura"));
    EXPECT_TRUE(bear->getAttachedCards().isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
}

TEST_F(AttachEffectTest, UndoIsRefusedOnceTheHostLeft)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Aura", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], aura, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], aura), Response::RespOk);
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[1]->moveCard(ges, zone(players[1], ZoneNames::TABLE), {&move}, zone(players[1], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    EXPECT_EQ(undoResolve(players[0]), Response::RespContextError);
}

TEST_F(AttachEffectTest, IllegalTargetIsTheUsualRefusal)
{
    startGame();
    Server_Card *ownBear = put(players[0], "Test Bear", ZoneNames::TABLE); // the Aura says Creature.OppCtrl
    Server_Card *aura = put(players[0], "Test Aura", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], aura, ownBear), Response::RespOk);
    EXPECT_EQ(resolve(players[0], aura), Response::RespContextError);
    EXPECT_NE(zone(players[0], ZoneNames::STACK)->getCard(aura->getId()), nullptr);
    EXPECT_TRUE(ownBear->getAttachedCards().isEmpty());
}

TEST_F(AttachEffectTest, ACurseIsLeftToThePlayers)
{
    startGame();
    Server_Card *curse = put(players[0], "Test Curse", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], curse, players[1]), Response::RespOk);
    EXPECT_NE(resolve(players[0], curse), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::STACK)->getCard(curse->getId()), nullptr);
}

} // namespace
