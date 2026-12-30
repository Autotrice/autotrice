/** @file fix_2106_archon_valor_cast_test.cpp
 *  @brief #2106: Archon of Valor's Reach's `CantBeCast | ValidCard$ Card.ChosenType` refuses spells of the type its
 *         controller chose, for every player, and follows the choice when it changes.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_eval_cache.h"
#include "game/server_game.h"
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
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is referenced by the server_remote library; this test is standalone, so it defines it.
RNG_Abstract *rng = nullptr;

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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext));
            }
        }
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
    int castRestricted() const
    {
        int n = 0;
        for (const Event_GameLogNotice &notice : notices) {
            n += notice.notice_type() == Event_GameLogNotice::CAST_RESTRICTED ? 1 : 0;
        }
        return n;
    }
    QList<Event_GameLogNotice> notices;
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

// The real Forge script of Archon of Valor's Reach (minus the keywords): the enter replacement makes the choice and
// the CantBeCast static reads it back as `ChosenType`.
const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"propaganda", "Name:Test Propaganda\nManaCost:2 U\nTypes:Enchantment\n"},
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\n"},
    {"archon",
     "Name:Test Archon\nManaCost:4 G W\nTypes:Creature Archon\nPT:5/6\n"
     "K:ETBReplacement:Other:ChooseT\n"
     "SVar:ChooseT:DB$ ChooseType | Type$ Card | ValidTypes$ Artifact,Enchantment,Instant,Sorcery,Planeswalker | "
     "SpellDescription$ As CARDNAME enters, choose artifact, enchantment, instant, sorcery, or planeswalker.\n"
     "S:Mode$ CantBeCast | ValidCard$ Card.ChosenType | Description$ Players can't cast spells of the chosen type.\n"},
    {"clone", "Name:Test Clone\nManaCost:4\nTypes:Creature Shapeshifter\nPT:0/1\n"
              "K:ETBReplacement:Copy:DBCopy:Optional\nSVar:DBCopy:DB$ Clone | Choices$ Creature.Other\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 5; ++i) {
        deck.addCard("Test Archon", "main");
        deck.addCard("Test Propaganda", "main");
    }
    deck.addCard("Test Rock", "main");
    deck.addCard("Test Clone", "main");
    return deck.writeToString_Native().toStdString();
}

class Fix2106ArchonValorCastTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        serverrules::setEvalCacheEnabledForTest(true); // as in a real game
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        serverrules::setEvalCacheEnabledForTest(false);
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
        game->setActivePhase(3); // first main phase: sorcery-speed casts and cost payments are accepted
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

    Response::ResponseCode send(const GameCommand &command, int playerIndex)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = players[playerIndex]->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Moves @p card from its zone to @p toZone as a client's Command_MoveCard, so the server's enter hook runs.
    void drag(Server_Card *card, const char *toZone)
    {
        const int player = card->getZone()->getPlayer()->getPlayerId();
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player);
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player);
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        ASSERT_EQ(send(command, player), Response::RespOk);
    }

    /// Answers the pending prompt, choosing the option with @p label.
    void answer(const QString &label)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr) << "no prompt to answer with " << label.toStdString();
        int option = -1;
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            if (pending->spec.options[i].label == label) {
                option = i;
                break;
            }
        }
        ASSERT_GE(option, 0) << label.toStdString();
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        cmd->add_option(unsigned(option));
        ASSERT_EQ(send(command, pending->responderId), Response::RespOk);
    }

    /// Plays @p card from @p fromZone to the stack; returns the response.
    Response::ResponseCode play(Server_Player *player, const char *fromZone, Server_Card *card)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(fromZone);
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(ZoneNames::STACK);
        move->set_x(0);
        move->set_y(0);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        return send(command, player->getPlayerId());
    }

    Response::ResponseCode payCost(Server_Player *player, Server_Card *card)
    {
        Command_PayCost pay;
        pay.set_card_id(card->getId());
        GameEventStorage ges;
        ResponseContainer rc(0);
        return player->cmdPayCost(pay, rc, ges);
    }

    /// Enters the Archon from the stack (as a resolving spell) and answers the enter choice with @p type. Returns the
    /// permanent.
    Server_Card *enterArchonChoosing(const QString &type)
    {
        Server_Card *archon = put(players[0], "Test Archon", ZoneNames::STACK);
        EXPECT_NE(archon, nullptr);
        GameCommand resolve;
        resolve.MutableExtension(Command_ResolveCard::ext)->set_card_id(archon->getId());
        EXPECT_EQ(send(resolve, players[0]->getPlayerId()), Response::RespOk);
        EXPECT_NE(game->getPendingResolve(), nullptr) << "the enter choice is asked";
        answer(type);
        EXPECT_EQ(game->getPendingResolve(), nullptr);
        return archon;
    }

    int castRestricted() const
    {
        return uis[0]->castRestricted();
    }
    QString lastReason() const
    {
        return QString::fromStdString(uis[0]->notices.last().reason());
    }
};

TEST_F(Fix2106ArchonValorCastTest, TheEnteredChoiceRefusesThatTypeForEveryPlayer)
{
    startGame();
    Server_Card *archon = enterArchonChoosing(QStringLiteral("Enchantment"));
    ASSERT_NE(archon, nullptr);
    ASSERT_EQ(archon->getChosenType(), QStringLiteral("Enchantment"));

    // A creature is not the chosen type: it is still castable and its cost can be paid (checked first, before any
    // refused spell sits on the stack).
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(play(players[0], ZoneNames::HAND, bear), Response::RespOk);
    EXPECT_EQ(castRestricted(), 0);
    EXPECT_EQ(payCost(players[0], bear), Response::RespOk);

    // The controller itself: the reported case (Propaganda after choosing enchantment). The cast is never refused
    // outright (manual play works), but the automated cast step is: the notice names the Archon's static and the cost
    // can't be paid.
    Server_Card *ownPropaganda = put(players[0], "Test Propaganda", ZoneNames::HAND);
    ASSERT_NE(ownPropaganda, nullptr);
    EXPECT_EQ(play(players[0], ZoneNames::HAND, ownPropaganda), Response::RespOk);
    EXPECT_EQ(castRestricted(), 1);
    EXPECT_TRUE(lastReason().contains(QLatin1String("forbids casting"))) << lastReason().toStdString();
    EXPECT_EQ(payCost(players[0], ownPropaganda), Response::RespContextError);

    // Another player: "Players can't cast" is everyone.
    Server_Card *otherPropaganda = put(players[1], "Test Propaganda", ZoneNames::HAND);
    ASSERT_NE(otherPropaganda, nullptr);
    EXPECT_EQ(play(players[1], ZoneNames::HAND, otherPropaganda), Response::RespOk);
    EXPECT_EQ(castRestricted(), 2);
    EXPECT_TRUE(lastReason().contains(QLatin1String("forbids casting"))) << lastReason().toStdString();
    EXPECT_EQ(payCost(players[1], otherPropaganda), Response::RespContextError);
}

TEST_F(Fix2106ArchonValorCastTest, NothingIsRefusedUntilAChoiceIsMade)
{
    startGame();
    Server_Card *archon = put(players[0], "Test Archon", ZoneNames::HAND);
    ASSERT_NE(archon, nullptr);
    drag(archon, ZoneNames::TABLE);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the enter choice is asked";
    ASSERT_TRUE(archon->getChosenType().isEmpty());

    // With no type chosen yet `ChosenType` matches nothing: no spell is refused.
    Server_Card *before = put(players[0], "Test Propaganda", ZoneNames::HAND);
    ASSERT_NE(before, nullptr);
    EXPECT_EQ(play(players[0], ZoneNames::HAND, before), Response::RespOk);
    EXPECT_EQ(castRestricted(), 0);

    answer(QStringLiteral("Enchantment"));
    Server_Card *after = put(players[0], "Test Propaganda", ZoneNames::HAND);
    ASSERT_NE(after, nullptr);
    EXPECT_EQ(play(players[0], ZoneNames::HAND, after), Response::RespOk);
    EXPECT_EQ(castRestricted(), 1);
}

TEST_F(Fix2106ArchonValorCastTest, ANewChoiceOnReentryReplacesTheOldOne)
{
    startGame();
    Server_Card *archon = enterArchonChoosing(QStringLiteral("Enchantment"));
    ASSERT_NE(archon, nullptr);

    Server_Card *first = put(players[0], "Test Propaganda", ZoneNames::HAND);
    ASSERT_NE(first, nullptr);
    EXPECT_EQ(play(players[0], ZoneNames::HAND, first), Response::RespOk);
    EXPECT_EQ(castRestricted(), 1);

    // Blink it: leaving the battlefield clears the choice, and entering again asks for a new one.
    drag(archon, ZoneNames::GRAVE);
    EXPECT_TRUE(archon->getChosenType().isEmpty());
    drag(archon, ZoneNames::TABLE);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(QStringLiteral("Artifact"));
    ASSERT_EQ(archon->getChosenType(), QStringLiteral("Artifact"));

    // The old type is castable again and the new one is refused.
    Server_Card *second = put(players[0], "Test Propaganda", ZoneNames::HAND);
    ASSERT_NE(second, nullptr);
    EXPECT_EQ(play(players[0], ZoneNames::HAND, second), Response::RespOk);
    EXPECT_EQ(castRestricted(), 1);
    Server_Card *rock = put(players[0], "Test Rock", ZoneNames::HAND);
    ASSERT_NE(rock, nullptr);
    EXPECT_EQ(play(players[0], ZoneNames::HAND, rock), Response::RespOk);
    EXPECT_EQ(castRestricted(), 2);
}

TEST_F(Fix2106ArchonValorCastTest, ACopysOwnChoiceDoesNotReplaceTheOriginals)
{
    startGame();
    Server_Card *archon = put(players[0], "Test Archon", ZoneNames::HAND);
    ASSERT_NE(archon, nullptr);
    drag(archon, ZoneNames::TABLE);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(QStringLiteral("Enchantment"));
    ASSERT_EQ(archon->getChosenType(), QStringLiteral("Enchantment"));

    // A Clone copying the Archon enters and makes its own choice.
    Server_Card *clone = put(players[0], "Test Clone", ZoneNames::HAND);
    ASSERT_NE(clone, nullptr);
    drag(clone, ZoneNames::TABLE);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    bool cardChoice = false;
    for (const PromptOption &option : game->getPendingResolve()->spec.options) {
        cardChoice = cardChoice || option.label == QStringLiteral("Test Archon");
    }
    ASSERT_TRUE(cardChoice) << "the clone is asked what to copy";
    answer(QStringLiteral("Test Archon"));
    EXPECT_EQ(clone->getCopyOf(), QStringLiteral("Test Archon"));
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(QStringLiteral("Artifact"));
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(clone->getChosenType(), QStringLiteral("Artifact"));
    EXPECT_EQ(archon->getChosenType(), QStringLiteral("Enchantment")) << "the copy's choice is its own";

    // The original still refuses enchantments; the copy refuses artifacts.
    Server_Card *propaganda = put(players[0], "Test Propaganda", ZoneNames::HAND);
    ASSERT_NE(propaganda, nullptr);
    EXPECT_EQ(play(players[0], ZoneNames::HAND, propaganda), Response::RespOk);
    EXPECT_EQ(castRestricted(), 1);
    Server_Card *rock = put(players[0], "Test Rock", ZoneNames::HAND);
    ASSERT_NE(rock, nullptr);
    EXPECT_EQ(play(players[0], ZoneNames::HAND, rock), Response::RespOk);
    EXPECT_EQ(castRestricted(), 2);
}

} // namespace
