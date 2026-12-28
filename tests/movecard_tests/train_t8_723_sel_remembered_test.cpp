/** @file train_t8_723_sel_remembered_test.cpp
 *  @brief t8-723: the real Unforge (`Bookkeeping | RememberAll$ Creature.EquippedByTargeted`) damages the equipped
 *         creature, destroys an unattached Equipment with no damage, and undo restores both; the real Phyrexian
 *         Grimoire (`RememberAll$ Card.TopGraveyard2+YouCtrl`) offers the targeted opponent the top two cards only.
 *  @ingroup Tests
 */

#include "game/effect_duration.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The server library refers to the global RNG; a standalone test defines its own (the grouped suite shares one).
RNG_Abstract *rng = nullptr;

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

const char *kScripts[][2] = {
    {"unforge", "Name:Unforge\nManaCost:2 R\nTypes:Instant\n"
                "A:SP$ TargetOnly | ValidTgts$ Equipment | IsCurse$ True | SubAbility$ DBRem | StackDescription$ "
                "SpellDescription | SpellDescription$ Destroy target Equipment. If that Equipment was attached to a "
                "creature, CARDNAME deals 2 damage to that creature.\n"
                "SVar:DBRem:DB$ Bookkeeping | RememberAll$ Creature.EquippedByTargeted | StackDescription$ None | "
                "SubAbility$ DBDestroy\n"
                "SVar:DBDestroy:DB$ Destroy | Defined$ Targeted | SubAbility$ DBDmg | StackDescription$ None\n"
                "SVar:DBDmg:DB$ DealDamage | Defined$ Remembered | NumDmg$ 2 | ConditionDefined$ Remembered | "
                "ConditionPresent$ Creature | ConditionCompare$ EQ1 | StackDescription$ None | SubAbility$ DBCleanup\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                "Oracle:Destroy target Equipment. If that Equipment was attached to a creature, Unforge deals 2 "
                "damage to that creature.\n"},
    {"grimoire", "Name:Phyrexian Grimoire\nManaCost:3\nTypes:Artifact Book\n"
                 "A:AB$ Bookkeeping | Cost$ 4 T | RememberAll$ Card.TopGraveyard2+YouCtrl | RememberZone$ Graveyard | "
                 "SubAbility$ DBChoose | StackDescription$ None | SpellDescription$ Target opponent chooses one of the "
                 "top two cards of your graveyard. Exile that card and put the other one into your hand.\n"
                 "SVar:DBChoose:DB$ ChooseCard | ValidTgts$ Opponent | Choices$ Card.IsRemembered | ChoiceZone$ "
                 "Graveyard | Mandatory$ True | ForgetChosen$ True | SubAbility$ DBExile\n"
                 "SVar:DBExile:DB$ ChangeZone | Defined$ ChosenCard | Origin$ Graveyard | Destination$ Exile | "
                 "SubAbility$ DBReturn\n"
                 "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Graveyard | Destination$ Hand | "
                 "SubAbility$ DBCleanup\n"
                 "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                 "AI:RemoveDeck:All\nSVar:NeedsOrderedGraveyard:TRUE\n"
                 "Oracle:{4}, {T}: Target opponent chooses one of the top two cards of your graveyard. Exile that card "
                 "and put the other one into your hand.\n"},
    {"sword", "Name:Test Sword\nManaCost:2\nTypes:Artifact Equipment\nK:Equip:1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/4\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Unforge", "Test Sword", "Test Bear", "Phyrexian Grimoire"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Bear", "main"); // three Bears in all, for the graveyard depth test
    }
    return deck.writeToString_Native().toStdString();
}

class SelRememberedTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *card : to->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode resolveAimed(Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(players[0]->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(players[0]->getPlayerId());
        arrow.set_target_zone(target->getZone()->getName().toStdString());
        arrow.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage g1;
        EXPECT_EQ(players[0]->cmdCreateArrow(arrow, rc, g1), Response::RespOk);
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        GameEventStorage g2;
        const Response::ResponseCode response = players[0]->cmdResolveCard(cmd, rc, g2);
        g2.sendToGame(game);
        return response;
    }

    Response::ResponseCode undo()
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->cmdUndoResolve(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }
};

} // namespace

TEST_F(SelRememberedTest, UnforgeSupportsTheEquippedByTargetedChain)
{
    const auto lookup = server.library.find("Unforge");
    ASSERT_TRUE(lookup);
    const rules::FaceSupport s = rules::checkSupport(lookup.script->faces[lookup.face]);
    EXPECT_TRUE(s.abilities.value(0).supported) << s.vetoReasons.join(",").toStdString();
}

TEST_F(SelRememberedTest, UnforgeDamagesTheEquippedCreatureAndUndoRestoresIt)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    bear->setPT("2/4");
    Server_Card *sword = put(players[0], "Test Sword", ZoneNames::TABLE);
    sword->setParentCard(bear);
    Server_Card *spell = put(players[0], "Unforge", ZoneNames::STACK);
    ASSERT_EQ(resolveAimed(spell, sword), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 2);
    EXPECT_EQ(sword->getZone()->getName(), QString(ZoneNames::GRAVE));
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(sword->getZone()->getName(), QString(ZoneNames::TABLE));
}

TEST_F(SelRememberedTest, UnforgeOnAnUnattachedEquipmentDestroysItAndDamagesNothing)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    bear->setPT("2/4");
    Server_Card *sword = put(players[0], "Test Sword", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Unforge", ZoneNames::STACK);
    // No creature is equipped, so nothing is remembered: the damage step is a no-op and the Equipment is destroyed.
    ASSERT_EQ(resolveAimed(spell, sword), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(sword->getZone()->getName(), QString(ZoneNames::GRAVE));
}

TEST_F(SelRememberedTest, PhyrexianGrimoireOffersTheOpponentOnlyTheTopTwoGraveyardCards)
{
    // The real script: `RememberAll$ Card.TopGraveyard2+YouCtrl` remembers the top two cards of the caster's
    // graveyard, and the targeted opponent chooses between them (the third card is not on offer).
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *grimoire = put(players[0], "Phyrexian Grimoire", ZoneNames::TABLE);
    Command_ActivateAbility activate;
    activate.set_card_id(grimoire->getId());
    activate.set_ability_index(0);
    activate.set_pay_cost(false);
    ResponseContainer rc(0);
    GameEventStorage activateGes;
    ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, activateGes), Response::RespOk);
    Server_CardZone *stack = players[0]->getZones().value(ZoneNames::STACK);
    ASSERT_FALSE(stack->getCards().isEmpty());
    Server_Card *token = stack->getCards().last();
    Command_CreateArrow arrow; // the targeted opponent
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(token->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    GameEventStorage arrowGes;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowGes), Response::RespOk);
    Command_ResolveCard resolve;
    resolve.set_card_id(token->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(resolve, rc, ges), Response::RespOk);
    Event_PromptRequest ask;
    for (const auto *item : ges.getGameEventList()) {
        if (item->getGameEvent().HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            ask = item->getGameEvent().GetExtension(Event_PromptRequest::ext);
        }
    }
    ASSERT_TRUE(ask.has_prompt()) << "the opponent's choice is asked, not refused";
    EXPECT_EQ(ask.prompt().options_size(), 2);
    EXPECT_EQ(ask.prompt().responder_player_id(), players[1]->getPlayerId());
}
