/** @file t8_638_zone_move_untap_and_phase_replacements_test.cpp
 *  @brief t8-638: "as this enters, pay any amount of life" (replacement:Moved.StoreSVar).
 *         Game tests use made-up scripts in the Forge shape; one support test reads the real scripts from
 *         FORGE_CARDSFOLDER.
 *  @ingroup Tests
 */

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

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

/// Returns the lowest number unless the test queued draws: then each call takes the next one, so a number drawn
/// twice by mistake is visible as a different value.
class QuietRng : public RNG_Abstract
{
public:
    QList<unsigned int> queued;
    unsigned int rand(int min, int) override
    {
        return queued.isEmpty() ? static_cast<unsigned int>(min) : queued.takeFirst();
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

// The Forge shape shared by Minion of the Wastes, Nameless Race and Phyrexian Processor.
#define PAY_LIFE_LINES(extra)                                                                                          \
    "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ PayLife | "                       \
    "ReplacementResult$ Updated\n"                                                                                     \
    "SVar:PayLife:AB$ StoreSVar | Cost$ Mandatory PayLife<X>" extra                                                    \
    " | SVar$ LifePaidOnETB | Type$ Calculate | Expression$ X\n"                                                       \
    "SVar:X:Count$xPaid\nSVar:LifePaidOnETB:Number$0\n"
#define PAID_PT                                                                                                        \
    "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ LifePaidOnETB | SetToughness$ LifePaidOnETB\n"

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"whitebear", "Name:Test White Bear\nManaCost:1 W\nTypes:Creature Bear\nPT:2/2\n"},
    {"wastes", "Name:Test Wastes\nManaCost:3 B\nTypes:Creature Minion\nPT:*/*\n" PAY_LIFE_LINES("") PAID_PT},
    {"race", "Name:Test Race\nManaCost:3 B\nTypes:Creature\nPT:*/*\n" PAY_LIFE_LINES(" | XMax$ Limit") PAID_PT
     "SVar:Limit:SVar$Active/Plus.Buried\nSVar:Active:Count$Valid Permanent.White+!token+OppCtrl\n"
     "SVar:Buried:Count$ValidGraveyard Card.White+OppCtrl\n"},
    {"raise", "Name:Test Raise\nManaCost:3 B\nTypes:Sorcery\n"
              "A:SP$ ChangeZoneAll | Origin$ Graveyard | Destination$ Battlefield | ChangeType$ Creature.YouOwn\n"},
    {"processor",
     "Name:Test Processor\nManaCost:4\nTypes:Artifact\n" PAY_LIFE_LINES(
         "") "A:AB$ Token | Cost$ T | TokenScript$ test_x_x_minion | TokenOwner$ You | TokenPower$ LifePaidOnETB | "
             "TokenToughness$ LifePaidOnETB | SpellDescription$ Create a Minion token.\n"},
    // Another cost in the same place is not this form.
    {"otherform", "Name:Test Other Form\nManaCost:1\nTypes:Artifact\n"
                  "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ PayLife | "
                  "ReplacementResult$ Updated\n"
                  "SVar:PayLife:AB$ StoreSVar | Cost$ Mandatory Discard<X/Card> | SVar$ Paid | Type$ Calculate | "
                  "Expression$ X\nSVar:X:Count$xPaid\nSVar:Paid:Number$0\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test White Bear", "Test Wastes", "Test Race", "Test Processor", "Test Raise"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PayLifeAsEntersTest : public ::testing::Test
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
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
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

    void moveByCommand(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    Response::ResponseCode answer(unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.add_option(option);
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }

    static QString noticeText(const GameEventStorage &ges)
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

    void SetUpTokens()
    {
        server.library.addTokenScript("test_x_x_minion", "Name:Minion Token\nManaCost:no cost\nColors:black\n"
                                                         "Types:Creature Phyrexian Minion\nPT:*/*\n");
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    Response::ResponseCode answerAmount(int amount, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.add_amount(amount);
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }

    /// Casts @p name (from the stack) and returns the card once the life prompt is open.
    Server_Card *castToPrompt(const QString &name)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        if (!spell) {
            return nullptr;
        }
        GameEventStorage ges;
        EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
        return spell;
    }

    static Server_Card *onTable(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }
};

QStringList vetoesOf(const QString &script)
{
    QStringList reasons;
    for (const rules::CardFace &face : rules::CardScript::parse(script).faces) {
        const auto support = rules::checkSupport(face);
        reasons << support.vetoReasons;
        for (const auto &ability : support.abilities) {
            reasons << ability.reasons;
        }
    }
    return reasons;
}

TEST_F(PayLifeAsEntersTest, TheExactFormIsSupportedAndAnotherCostIsNot)
{
    for (const auto &[path, text] : kScripts) {
        if (QString(path) == QLatin1String("wastes") || QString(path) == QLatin1String("race") ||
            QString(path) == QLatin1String("processor")) {
            EXPECT_EQ(vetoesOf(text), QStringList()) << path;
        } else if (QString(path) == QLatin1String("otherform")) {
            EXPECT_TRUE(vetoesOf(text).contains(QStringLiteral("replacement:Moved.StoreSVar")));
        }
    }
}

TEST_F(PayLifeAsEntersTest, TheRealScriptsClearTheReason)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    for (const char *file : {"m/minion_of_the_wastes.txt", "n/nameless_race.txt", "p/phyrexian_processor.txt"}) {
        QFile f(folder + "/" + file);
        ASSERT_TRUE(f.open(QIODevice::ReadOnly)) << file;
        EXPECT_EQ(vetoesOf(QString::fromUtf8(f.readAll())), QStringList()) << file;
    }
}

TEST_F(PayLifeAsEntersTest, TheLifePaidIsPowerAndToughnessAndUndoGivesItBack)
{
    startGame();
    Server_Card *spell = castToPrompt("Test Wastes");
    ASSERT_NE(spell, nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.min, 0);
    EXPECT_EQ(game->getPendingResolve()->spec.max, 40); // CR 119.4: no more than the life total
    GameEventStorage over;
    EXPECT_NE(answerAmount(41, over), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answerAmount(7, done), Response::RespOk) << noticeText(done).toStdString();
    Server_Card *minion = onTable(players[0], "Test Wastes");
    ASSERT_NE(minion, nullptr);
    EXPECT_EQ(life(players[0]), 33);
    EXPECT_EQ(minion->getPT(), QStringLiteral("7/7"));

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(onTable(players[0], "Test Wastes"), nullptr);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_FALSE(zone(players[0], ZoneNames::STACK)->getCards().first()->getChosenNumber().has_value());
}

TEST_F(PayLifeAsEntersTest, AMoveByHandAsksTooAndTheAnswerUndoes)
{
    startGame();
    // By command, as a client moves it: the enter batch runs when the command ends.
    Server_Card *minion = put(players[0], "Test Wastes", ZoneNames::HAND);
    ASSERT_NE(minion, nullptr);
    moveByCommand(players[0], minion);
    minion = onTable(players[0], "Test Wastes");
    ASSERT_NE(minion, nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(life(players[0]), 40);
    GameEventStorage done;
    ASSERT_EQ(answerAmount(5, done), Response::RespOk) << noticeText(done).toStdString();
    EXPECT_EQ(life(players[0]), 35);
    EXPECT_EQ(minion->getPT(), QStringLiteral("5/5"));
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_FALSE(minion->getChosenNumber().has_value());
}

TEST_F(PayLifeAsEntersTest, TwoEnteringTogetherPayOutOfOneLifeTotalAndUndoRefundsBoth)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Wastes", ZoneNames::GRAVE), nullptr);
    ASSERT_NE(put(players[0], "Test Wastes", ZoneNames::GRAVE), nullptr);
    // By command, as a client resolves it: the enter batch runs when the command ends.
    Server_Card *raise = put(players[0], "Test Raise", ZoneNames::STACK);
    ASSERT_NE(raise, nullptr);
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(raise->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.max, 40);
    GameEventStorage first;
    ASSERT_EQ(answerAmount(30, first), Response::RespOk) << noticeText(first).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.max, 10);
    GameEventStorage over;
    EXPECT_NE(answerAmount(11, over), Response::RespOk);
    GameEventStorage second;
    ASSERT_EQ(answerAmount(9, second), Response::RespOk) << noticeText(second).toStdString();
    EXPECT_EQ(life(players[0]), 1);
    GameEventStorage undo;
    // Each permanent's payment is its own record: one undo gives back the last, the next the first.
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(life(players[0]), 10);
    GameEventStorage again;
    ASSERT_EQ(undoResolve(players[0], again), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
}

TEST_F(PayLifeAsEntersTest, XMaxCountsOpponentsWhitePermanentsAndGraveyardCards)
{
    startGame();
    ASSERT_NE(put(players[1], "Test White Bear"), nullptr);
    ASSERT_NE(put(players[2], "Test White Bear", ZoneNames::GRAVE), nullptr);
    ASSERT_NE(castToPrompt("Test Race"), nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.max, 2);
    GameEventStorage over;
    EXPECT_NE(answerAmount(3, over), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answerAmount(2, done), Response::RespOk) << noticeText(done).toStdString();
    Server_Card *race = onTable(players[0], "Test Race");
    ASSERT_NE(race, nullptr);
    EXPECT_EQ(life(players[0]), 38);
    EXPECT_EQ(race->getPT(), QStringLiteral("2/2"));
}

TEST_F(PayLifeAsEntersTest, TheProcessorTokenIsAsBigAsTheLifePaid)
{
    SetUpTokens();
    startGame();
    ASSERT_NE(castToPrompt("Test Processor"), nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage done;
    ASSERT_EQ(answerAmount(4, done), Response::RespOk) << noticeText(done).toStdString();
    Server_Card *processor = onTable(players[0], "Test Processor");
    ASSERT_NE(processor, nullptr);
    EXPECT_EQ(life(players[0]), 36);

    Command_ActivateAbility cmd;
    cmd.set_card_id(processor->getId());
    cmd.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage activated;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, activated), Response::RespOk)
        << noticeText(activated).toStdString();
    ASSERT_FALSE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
    GameEventStorage resolved;
    ASSERT_EQ(resolve(players[0], zone(players[0], ZoneNames::STACK)->getCards().last(), resolved), Response::RespOk)
        << noticeText(resolved).toStdString();
    Server_Card *token = onTable(players[0], "Minion Token");
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getPT(), QStringLiteral("4/4"));
}

} // namespace
