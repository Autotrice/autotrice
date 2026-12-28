/** @file train_t6_defcard_memory_zone_forms_b1_test.cpp
 *  @brief t6-defcard-memory-zone-forms-b1: memory forms outside their allow lists. `Animate` names its subject with
 *         the shared Defined reader (`Enchanted`, `Equipped`, `ChosenCard`, `Imprinted`) and `GainControl` with
 *         `ChosenCard` / `CorrectedSelf`, not with a per-effect allow list. Made-up scripts.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/control_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Animate names the host of the Aura with the shared Enchanted form.
    {"host_animator", "Name:Test Host Animator\nManaCost:G\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                      "A:AB$ Animate | Cost$ 0 | Defined$ Enchanted | Power$ 3 | Toughness$ 3\n"},
    // Animate names a card an earlier ChooseCard kept on the source with ChosenCard.
    {"chosen_animator", "Name:Test Chosen Animator\nManaCost:2\nTypes:Artifact\n"
                        "A:AB$ Animate | Cost$ 0 | Defined$ ChosenCard | Power$ 4 | Toughness$ 4\n"},
    // GainControl reads the same ChosenCard memory.
    {"chosen_stealer", "Name:Test Chosen Stealer\nManaCost:2\nTypes:Artifact\n"
                       "A:AB$ GainControl | Cost$ 0 | Defined$ ChosenCard | NewController$ You\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Host Animator", "Test Chosen Animator", "Test Chosen Stealer"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// The Animate/Control spec of one made-up `AB$` line.
rules::ScriptAbility linkOf(const char *text)
{
    return rules::ScriptAbility::parse(QString::fromLatin1(text));
}

class DefcardMemoryZoneFormsB1Test : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name);
    }

    /// Takes the first card called @p name from hand or library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size(); ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                    CardToMove cardMove;
                    cardMove.set_card_id(i); // the library addresses cards by position
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                        if (!before.contains(moved)) {
                            inHand = moved;
                        }
                    }
                    break;
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return move(player, inHand, to);
    }

    /// Moves a card with a client's Command_MoveCard, so the server recomputes afterwards.
    static Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Server_Card *activate(Server_Player *player, Server_Card *card, int index)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        const QList<Server_Card *> stack = zone(player, ZoneNames::STACK)->getCards();
        return stack.isEmpty() ? nullptr : stack.last();
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

/// Animate reads every attached / kept card form through the shared Defined reader.
TEST(DefcardMemoryZoneFormsB1SpecTest, AnimateReadsMemoryForms)
{
    for (const char *form : {"Enchanted", "Equipped", "ChosenCard", "Imprinted"}) {
        const rules::ScriptAbility link =
            linkOf((std::string("AB$ Animate | Defined$ ") + form + " | Power$ 1 | Toughness$ 1").c_str());
        const rules::AnimateSpec spec = rules::AnimateSpec::parse(link, {});
        EXPECT_TRUE(spec.unsupported.isEmpty()) << form << ": " << spec.unsupported.join(", ").toStdString();
    }
}

/// GainControl names cards with the same memory forms DefinedSpec already reads.
TEST(DefcardMemoryZoneFormsB1SpecTest, GainControlReadsMemoryForms)
{
    for (const char *form : {"ChosenCard", "CorrectedSelf", "Imprinted"}) {
        const rules::ScriptAbility link =
            linkOf((std::string("AB$ GainControl | Defined$ ") + form + " | NewController$ You").c_str());
        const rules::ControlSpec spec = rules::ControlSpec::parse(link);
        EXPECT_TRUE(spec.reasons.isEmpty()) << form << ": " << spec.reasons.join(", ").toStdString();
    }
}

TEST_F(DefcardMemoryZoneFormsB1Test, AnimateReadsTheEnchantedHost)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Host Animator", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(aura, nullptr);
    aura->setParentCard(bear);
    ASSERT_EQ(aura->getParentCard(), bear);

    Server_Card *token = activate(players[0], aura, 0);
    ASSERT_NE(token, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QString("3/3")) << refusalOf(ges).toStdString();
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QString("2/2"));
}

TEST_F(DefcardMemoryZoneFormsB1Test, AnimateReadsTheChosenCard)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *animator = put(players[0], "Test Chosen Animator", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(animator, nullptr);
    animator->setChosenCards({bear});

    Server_Card *token = activate(players[0], animator, 0);
    ASSERT_NE(token, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QString("4/4")) << refusalOf(ges).toStdString();
}

TEST_F(DefcardMemoryZoneFormsB1Test, GainControlReadsTheChosenCard)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *stealer = put(players[0], "Test Chosen Stealer", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(stealer, nullptr);
    ASSERT_EQ(bear->getZone()->getPlayer()->getPlayerId(), players[1]->getPlayerId());
    stealer->setChosenCards({bear});

    Server_Card *token = activate(players[0], stealer, 0);
    ASSERT_NE(token, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(bear->getZone()->getPlayer()->getPlayerId(), players[0]->getPlayerId()) << refusalOf(ges).toStdString();
}

} // namespace
