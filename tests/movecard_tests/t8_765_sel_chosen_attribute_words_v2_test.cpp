/** @file t8_765_sel_chosen_attribute_words_v2_test.cpp
 *  @brief t8-765: protection from a quality the permanent chose as it entered (odd or even mana values; every mana
 *         value but a number drawn at random). The real Forge scripts are read from FORGE_CARDSFOLDER; the zaps and
 *         the reanimation are made up.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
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
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
{
public:
    bool high = false;
    int calls = 0;
    bool counting = false; ///< every draw is one higher than the last, so a re-draw shows
    unsigned int rand(int min, int max) override
    {
        ++calls;
        if (counting) {
            return static_cast<unsigned int>(min + (calls - 1) % (max - min + 1));
        }
        return static_cast<unsigned int>(high ? max : min);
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

#define ZAP(path, name, cost)                                                                                          \
    {                                                                                                                  \
        path, "Name:" name "\nManaCost:" cost "\nTypes:Sorcery\n"                                                      \
              "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 1\n"                                                   \
    }

const char *kScripts[][2] = {
    ZAP("zapone", "Test Zap One", "R"),
    ZAP("zaptwo", "Test Zap Two", "1 R"),
    ZAP("zapfour", "Test Zap Four", "3 R"),
    {"raise", "Name:Test Raise\nManaCost:B\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature.YouOwn\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:4/4\n"},
    {"watcher", "Name:Test Parity Watcher\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
                "T:Mode$ SpellCast | ValidCard$ Card.cmcChosenEvenOdd | ValidActivatingPlayer$ Opponent | "
                "TriggerZones$ Battlefield | Execute$ TrigDraw\n"
                "SVar:TrigDraw:DB$ Draw | Defined$ You\n"},
    {"drawthenask", "Name:Test Draw Then Ask\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
                    "K:ETBReplacement:Other:ChooseNum\n"
                    "SVar:ChooseNum:DB$ ChooseNumber | Min$ 1 | Max$ 9 | Defined$ You | Random$ True\n"
                    "K:Devour:1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

const char *const kLavabrink = "l/lavabrink_venturer.txt";
const char *const kHaktos = "h/haktos_the_unscarred.txt";
const char *const kGollum = "g/gollum_riddle_master.txt";

QString forgeScript(const char *path)
{
    QFile file(qEnvironmentVariable("FORGE_CARDSFOLDER") + QLatin1Char('/') + QLatin1String(path));
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Lavabrink Venturer", "Haktos the Unscarred", "Gollum, Riddle Master", "Test Parity Watcher", "Test Draw Then Ask",
                             "Test Zap One",
                             "Test Zap Two", "Test Zap Four", "Test Raise", "Test Bear"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QStringList reasonsOf(const rules::CardFace &face)
{
    const rules::FaceSupport s = rules::checkSupport(face);
    QStringList out = s.vetoReasons;
    for (const rules::AbilitySupport &a : s.abilities) {
        out += a.reasons;
    }
    for (const rules::KeywordSupport &k : s.keywordLines) {
        out += k.reasons;
    }
    return out;
}

class ChosenAttributeTest : public ::testing::Test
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
        if (qEnvironmentVariable("FORGE_CARDSFOLDER").isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (const char *path : {kLavabrink, kHaktos, kGollum}) {
            server.library.addScript(path, forgeScript(path));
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

    /// A card from the library or hand to @p to, outside any command (so nothing triggers off it).
    Server_Card *place(Server_Player *p, const QString &name, const char *to)
    {
        return put(p, name, to);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode answer(const QList<int> &picks)
    {
        const PendingResolve *pending = game->getPendingResolve();
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        for (int pick : picks) {
            response.add_option(pick);
        }
        auto *responder = qobject_cast<Server_Player *>(game->getPlayers().value(pending->responderId));
        GameCommand command;
        command.MutableExtension(Command_PromptResponse::ext)->CopyFrom(response);
        return send(responder, command);
    }

    /// Answers a number prompt (PickAmounts) with @p amount for its one option.
    Response::ResponseCode answerAmount(int amount)
    {
        const PendingResolve *pending = game->getPendingResolve();
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        response.add_amount(amount);
        auto *responder = qobject_cast<Server_Player *>(game->getPlayers().value(pending->responderId));
        GameCommand command;
        command.MutableExtension(Command_PromptResponse::ext)->CopyFrom(response);
        return send(responder, command);
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    Response::ResponseCode cancelPrompt()
    {
        Command_PromptResponse response;
        response.set_prompt_id(game->getPendingResolve()->promptId);
        response.set_cancel(true);
        GameEventStorage ges;
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(response, rc, ges);
    }

    Response::ResponseCode undo()
    {
        GameEventStorage ges;
        return undoResolve(players[0], ges);
    }

    Server_Card *onTable(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    /// Player 0 moves @p name from hand to the battlefield by hand.
    Server_Card *enter(const QString &name)
    {
        Server_Card *card = place(players[0], name, ZoneNames::HAND);
        EXPECT_EQ(moveCmd(players[0], card, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
        return onTable(players[0], name);
    }

    /// Picks the open prompt's option labelled @p label.
    Response::ResponseCode pick(const QString &label)
    {
        const auto &options = game->getPendingResolve()->spec.options;
        for (int i = 0; i < options.size(); ++i) {
            if (options[i].label == label) {
                return answer({i});
            }
        }
        ADD_FAILURE() << "no option " << label.toStdString();
        return Response::RespContextError;
    }

    /// Player @p caster draws the arrow from @p spell to @p target and resolves it.
    Response::ResponseCode castAt(Server_Player *caster, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(caster->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        arrow.set_target_zone(target->getZone()->getName().toStdString());
        arrow.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(caster->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
        return send(caster, command);
    }

    /// Whether player 1's @p spell may target @p target; a spell that resolved is undone again.
    bool mayTarget(const QString &spell, const Server_Card *target)
    {
        Server_Card *card = place(players[1], spell, ZoneNames::STACK);
        if (castAt(players[1], card, target) != Response::RespOk) {
            return false; // the refused spell stays on the stack: moving it would add a newer undo entry
        }
        Command_UndoResolve undoCommand;
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[1]->cmdUndoResolve(undoCommand, rc, ges), Response::RespOk);
        return true;
    }

    static QString protectionOf(const ScriptedServer &scripted, const Server_Card *card)
    {
        for (const QString &keyword : combatKeywordsOf(scripted.library, card)) {
            if (keyword.startsWith(QLatin1String("Protection"))) {
                return keyword.section(QLatin1Char(':'), 0, 1);
            }
        }
        return {};
    }
};
} // namespace

TEST(ChosenAttributeScripts, RealForgeScriptsAreFullySupported)
{
    if (qEnvironmentVariable("FORGE_CARDSFOLDER").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    for (const char *path : {kLavabrink, kHaktos, kGollum}) {
        const rules::CardScript script = rules::CardScript::parse(forgeScript(path));
        ASSERT_FALSE(script.faces.isEmpty()) << path;
        EXPECT_EQ(reasonsOf(script.faces[0]).join(" | ").toStdString(), "") << path;
    }
}

// The quality is only readable when the permanent itself stores the choice and itself gets the protection.
TEST(ChosenAttributeScripts, ProtectionWithoutAStoredChoiceStaysManual)
{
    const QString parity = QStringLiteral("Protection:Card.cmcChosenEvenOdd");
    const rules::CardScript noChoice =
        rules::CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature\nPT:1/1\n"
                                                "S:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ %1\n")
                                     .arg(parity));
    EXPECT_TRUE(reasonsOf(noChoice.faces[0]).contains(QStringLiteral("keyword:") + parity));
    const rules::CardScript others =
        rules::CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature\nPT:1/1\n"
                                                "K:ETBReplacement:Other:C\nSVar:C:DB$ ChooseEvenOdd | Defined$ You\n"
                                                "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ %1\n")
                                     .arg(parity));
    EXPECT_TRUE(reasonsOf(others.faces[0]).contains(QStringLiteral("keyword:") + parity));
}

TEST_F(ChosenAttributeTest, VenturerHasProtectionFromTheChosenParityAndUndoForgetsIt)
{
    startGame();
    put(players[0], "Test Bear");
    Server_Card *venturer = enter("Lavabrink Venturer");
    ASSERT_NE(venturer, nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "odd or even is asked for";
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 2);
    ASSERT_EQ(pick("Even"), Response::RespOk);
    EXPECT_TRUE(venturer->chosenSummary().contains("Even"));
    EXPECT_EQ(protectionOf(server, venturer), "Protection:Card.cmcEven,Emblem.cmcEven");
    EXPECT_FALSE(mayTarget("Test Zap Two", venturer)) << "mana value 2 is even";
    EXPECT_TRUE(mayTarget("Test Zap One", venturer));
}

TEST_F(ChosenAttributeTest, UndoingTheVenturersChoiceForgetsIt)
{
    startGame();
    put(players[0], "Test Bear");
    Server_Card *venturer = enter("Lavabrink Venturer");
    ASSERT_NE(venturer, nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(pick("Even"), Response::RespOk);
    ASSERT_TRUE(protectionOf(server, venturer).contains("cmcEven"));

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_FALSE(venturer->chosenSummary().contains("Even"));
    EXPECT_FALSE(protectionOf(server, venturer).contains("cmcEven"));
}

TEST_F(ChosenAttributeTest, ResolvingTheVenturerAsksAndOddIsTheOtherHalf)
{
    startGame();
    put(players[0], "Test Bear");
    Server_Card *spell = place(players[0], "Lavabrink Venturer", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(pick("Odd"), Response::RespOk);
    Server_Card *venturer = onTable(players[0], "Lavabrink Venturer");
    ASSERT_NE(venturer, nullptr);
    EXPECT_EQ(protectionOf(server, venturer), "Protection:Card.cmcOdd,Emblem.cmcOdd");
    EXPECT_FALSE(mayTarget("Test Zap One", venturer));
    EXPECT_TRUE(mayTarget("Test Zap Two", venturer));
    ASSERT_EQ(moveCmd(players[0], venturer, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    for (const Server_Card *card : zone(players[0], ZoneNames::GRAVE)->getCards()) {
        EXPECT_FALSE(card->chosenSummary().contains("Odd")) << "a new object chose nothing";
    }
}

TEST_F(ChosenAttributeTest, AVenturerPutOntoTheBattlefieldByAnEffectAsksToo)
{
    startGame();
    put(players[0], "Test Bear");
    Server_Card *dead = place(players[0], "Lavabrink Venturer", ZoneNames::GRAVE);
    Server_Card *spell = place(players[0], "Test Raise", ZoneNames::STACK);
    ASSERT_EQ(castAt(players[0], spell, dead), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "odd or even";
    ASSERT_EQ(pick("Even"), Response::RespOk);
    Server_Card *venturer = onTable(players[0], "Lavabrink Venturer");
    ASSERT_NE(venturer, nullptr);
    EXPECT_EQ(protectionOf(server, venturer), "Protection:Card.cmcEven,Emblem.cmcEven");
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(onTable(players[0], "Lavabrink Venturer"), nullptr);
}

TEST_F(ChosenAttributeTest, AVenturerThatChoseNothingHasNoReadableProtection)
{
    startGame();
    Server_Card *venturer = place(players[0], "Lavabrink Venturer", ZoneNames::TABLE);
    ASSERT_NE(venturer, nullptr);
    EXPECT_FALSE(protectionOf(server, venturer).contains("cmc"));
}

TEST_F(ChosenAttributeTest, GollumsTriggerReadsTheParityItStored)
{
    startGame();
    Server_Card *gollum = enter("Gollum, Riddle Master");
    ASSERT_NE(gollum, nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(pick("Even"), Response::RespOk);
    const auto offers = [&]() {
        int n = 0;
        for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
            n += card->isOfferedTrigger() ? 1 : 0;
        }
        return n;
    };

    Server_Card *odd = place(players[1], "Test Zap One", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[1], odd, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(offers(), 0) << "mana value 1 is not the chosen quality";
    Server_Card *even = place(players[1], "Test Zap Two", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[1], even, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(offers(), 1);

    // The offered trigger resolves: its Charm modes are asked and the picked one runs.
    Server_Card *offered = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offered = card;
        }
    }
    ASSERT_NE(offered, nullptr);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(resolveCmd(players[0], offered), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the Charm asks for a mode";
    ASSERT_EQ(pick("Draw a card."), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);
}

// One cast event, two watchers: the one that stored a parity must not hand it to the one that stored none.
TEST_F(ChosenAttributeTest, AWatcherWithoutAStoredParityDoesNotReadAnotherWatchersParity)
{
    startGame();
    Server_Card *gollum = enter("Gollum, Riddle Master");
    ASSERT_NE(gollum, nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(pick("Even"), Response::RespOk);
    ASSERT_NE(place(players[0], "Test Parity Watcher", ZoneNames::TABLE), nullptr) << "chose nothing";

    Server_Card *even = place(players[1], "Test Zap Two", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[1], even, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    const QList<Server_Card *> found = offers(players[0]);
    ASSERT_EQ(found.size(), 1) << "only the Gollum has a parity to compare";
}

// A random draw is kept when another choice on the same permanent pauses the entry and the plan is rebuilt.
TEST_F(ChosenAttributeTest, ARandomDrawSurvivesTheEntryBeingReplanned)
{
    startGame();
    put(players[0], "Test Bear");
    Server_Card *spell = place(players[0], "Test Draw Then Ask", ZoneNames::STACK);
    testRng.counting = true;
    const int callsBefore = testRng.calls;
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the devour is asked";
    ASSERT_EQ(answer({0}), Response::RespOk);
    Server_Card *card = onTable(players[0], "Test Draw Then Ask");
    ASSERT_NE(card, nullptr);
    ASSERT_TRUE(card->getChosenNumber().has_value());
    EXPECT_EQ(testRng.calls - callsBefore, 1) << "one draw, however often the entry was planned";
}

TEST_F(ChosenAttributeTest, HaktosKeepsTheLowestDrawnValueToo)
{
    startGame();
    put(players[0], "Test Bear");
    Server_Card *haktos = enter("Haktos the Unscarred");
    ASSERT_NE(haktos, nullptr);
    EXPECT_EQ(haktos->getChosenNumber(), std::optional<int>(2));
    EXPECT_EQ(protectionOf(server, haktos), "Protection:Card.cmcNE2,Emblem");
    EXPECT_FALSE(mayTarget("Test Zap One", haktos));
    EXPECT_TRUE(mayTarget("Test Zap Two", haktos));
    EXPECT_FALSE(mayTarget("Test Zap Four", haktos));
}

TEST_F(ChosenAttributeTest, HaktosDrawsItsNumberAndKeepsOnlyThatManaValue)
{
    startGame();
    put(players[0], "Test Bear");
    testRng.high = true; // the draw between 2 and 4
    Server_Card *haktos = enter("Haktos the Unscarred");
    ASSERT_NE(haktos, nullptr);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "a random number asks nobody";
    EXPECT_EQ(haktos->getChosenNumber(), std::optional<int>(4));
    EXPECT_EQ(protectionOf(server, haktos), "Protection:Card.cmcNE4,Emblem");
    EXPECT_FALSE(mayTarget("Test Zap One", haktos));
    EXPECT_FALSE(mayTarget("Test Zap Two", haktos));
    EXPECT_TRUE(mayTarget("Test Zap Four", haktos));
}

TEST_F(ChosenAttributeTest, UndoingHaktosForgetsTheDrawnNumber)
{
    startGame();
    put(players[0], "Test Bear");
    testRng.high = true;
    Server_Card *haktos = enter("Haktos the Unscarred");
    ASSERT_NE(haktos, nullptr);
    ASSERT_TRUE(haktos->getChosenNumber().has_value());

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_FALSE(haktos->getChosenNumber().has_value());
    EXPECT_FALSE(protectionOf(server, haktos).contains("cmcNE"));
}
