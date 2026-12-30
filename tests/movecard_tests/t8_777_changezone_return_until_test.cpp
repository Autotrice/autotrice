/** @file t8_777_changezone_return_until_test.cpp
 *  @brief t8-777: `ReturnAbility$` / `ReturnValid$` on a `Duration$ UntilHostLeavesPlay` exile (Lagrella, the Magpie):
 * each returning card the selector names raises a "when it enters" trigger for the player who exiled it.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game_state_dump.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).
RNG_Abstract *rng;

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

const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";

/// The real script, read from the Forge cardsfolder (skipped when FORGE_CARDSFOLDER is not set).
QString realScript(const QString &relative)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    QFile file(folder + QLatin1Char('/') + relative);
    return !folder.isEmpty() && file.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(file.readAll())
                                                                                 : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Lagrella, the Magpie", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangeZoneReturnUntilTest : public ::testing::Test
{
protected:
    QString lagrellaScript;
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
        server.library.addScript("bear", kBear);
        lagrellaScript = realScript(QStringLiteral("l/lagrella_the_magpie.txt"));
        if (!lagrellaScript.isEmpty()) {
            server.library.addScript(QStringLiteral("lagrella_the_magpie"), lagrellaScript);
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
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Enters a card from hand onto the battlefield by a move, as a client would, and returns it.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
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
        return player->getZones().value(ZoneNames::TABLE)->getCard(card->getId());
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }
    static void move(Server_Player *player, const Server_Card *card, const char *from, const char *to)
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
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    static QList<Server_Card *> zoneCards(Server_Player *player, const char *zone)
    {
        return player->getZones().value(zone)->getCards();
    }

    static int offers(Server_Player *player)
    {
        int n = 0;
        for (Server_Card *card : zoneCards(player, ZoneNames::STACK)) {
            n += card->isOfferedTrigger() ? 1 : 0;
        }
        return n;
    }

    static int plusCounters(Server_Card *card)
    {
        return card->getCounter(card->counterIdForType(QStringLiteral("+1/+1")));
    }

    /// Resolves Lagrella's trigger with no arrow, so its controller is asked to pick, and answers the prompt with the
    /// options naming @p picks. Returns false when no prompt was opened.
    bool resolveByPrompt(const QList<const Server_Card *> &picks)
    {
        Server_Card *offer = offerOn(players[0]);
        EXPECT_NE(offer, nullptr);
        if (!offer) {
            return false;
        }
        EXPECT_EQ(resolve(players[0], offer), Response::RespOk);
        const PendingResolve *prompt = game->getPendingResolve();
        EXPECT_NE(prompt, nullptr);
        if (!prompt) {
            return false;
        }
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt->promptId);
        for (const Server_Card *pick : picks) {
            for (int i = 0; i < prompt->spec.options.size(); ++i) {
                if (prompt->spec.options.at(i).cardId == pick->getId() &&
                    prompt->spec.options.at(i).playerId == pick->getZone()->getPlayer()->getPlayerId()) {
                    cmd.add_option(i);
                }
            }
        }
        EXPECT_EQ(cmd.option_size(), picks.size());
        ResponseContainer rc(0);
        GameEventStorage ges;
        players[0]->cmdPromptResponse(cmd, rc, ges);
        return true;
    }

    /// Enters Lagrella and exiles the given creatures with its trigger.
    Server_Card *exileWithLagrella(const QList<Server_Card *> &targets)
    {
        Server_Card *lagrella = enter(players[0], "Lagrella, the Magpie");
        Server_Card *offer = offerOn(players[0]);
        EXPECT_NE(offer, nullptr);
        if (!offer) {
            return lagrella;
        }
        for (const Server_Card *target : targets) {
            EXPECT_EQ(arrow(players[0], offer, target), Response::RespOk);
        }
        EXPECT_EQ(resolve(players[0], offer), Response::RespOk);
        return lagrella;
    }
};

rules::FaceSupport supportOf(const QString &lines)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:Sample\nManaCost:1\nTypes:Creature Test\nPT:1/1\n") + lines);
    return rules::checkSupport(script.faces.first());
}

QString allReasons(const rules::FaceSupport &support)
{
    QStringList reasons = support.vetoReasons;
    for (const auto &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    return reasons.join(QLatin1String(", "));
}

/// An ETB exile with @p tail on the ChangeZone line and @p svar as DBReturn.
QString exileFace(const QString &tail, const QString &svar)
{
    QString text = QStringLiteral(
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigExile | "
        "TriggerDescription$ x\n"
        "SVar:TrigExile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature.Other");
    text += tail + QLatin1Char('\n');
    if (!svar.isEmpty()) {
        text += QStringLiteral("SVar:DBReturn:") + svar + QLatin1Char('\n');
    }
    return text;
}

const QString kUntil = QStringLiteral(" | Duration$ UntilHostLeavesPlay");
const QString kReturn = QStringLiteral(" | ReturnAbility$ DBReturn | ReturnValid$ Card.IsTriggerRemembered+YouCtrl");
const QString kPut =
    QStringLiteral("DB$ PutCounter | Defined$ TriggeredCardLKICopy | CounterType$ P1P1 | CounterNum$ 2");

} // namespace

TEST_F(ChangeZoneReturnUntilTest, LagrellaParsesFully)
{
    if (lagrellaScript.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER";
    }
    const rules::CardScript script = rules::CardScript::parse(lagrellaScript);
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    EXPECT_FALSE(support.vetoed) << allReasons(support).toStdString();
    EXPECT_EQ(allReasons(support).toStdString(), "");
}

TEST(ChangeZoneReturnUntilSupport, ReadableShapeIsSupportedAndOthersStayRefused)
{
    EXPECT_EQ(allReasons(supportOf(exileFace(kUntil + kReturn, kPut))).toStdString(), "");
    // Without ReturnValid$ every returned card counts.
    EXPECT_EQ(allReasons(supportOf(exileFace(kUntil + " | ReturnAbility$ DBReturn", kPut))).toStdString(), "");

    const auto refused = [](const QString &tail, const QString &svar, const char *reason) {
        const QString reasons = allReasons(supportOf(exileFace(tail, svar)));
        EXPECT_TRUE(reasons.contains(QLatin1String(reason))) << tail.toStdString() << ": " << reasons.toStdString();
    };
    refused(kReturn, kPut, "param:ChangeZone.ReturnAbility");
    refused(kUntil + " | ReturnValid$ Card.IsTriggerRemembered", kPut, "param:ChangeZone.ReturnValid");
    refused(kUntil + " | ReturnAbility$ DBReturn", QString(), "param:ChangeZone.ReturnAbility");
    refused(kUntil + " | ReturnAbility$ DBReturn", "DB$ NoSuchApi", "param:ChangeZone.ReturnAbility");
    refused(kUntil + " | ReturnAbility$ DBReturn",
            "DB$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1",
            "param:ChangeZone.ReturnAbility");
    refused(kUntil + " | ReturnAbility$ DBReturn | ReturnValid$ Card.noSuchThing", kPut,
            "param:ChangeZone.ReturnValid");
}

TEST_F(ChangeZoneReturnUntilTest, OnlyTheCardReturningUnderTheExilersControlTriggers)
{
    startGame();
    if (lagrellaScript.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER";
    }
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *lagrella = exileWithLagrella({mine, theirs});
    ASSERT_EQ(zoneCards(players[0], ZoneNames::EXILE).size(), 1);
    ASSERT_EQ(zoneCards(players[1], ZoneNames::EXILE).size(), 1);
    ASSERT_EQ(offers(players[0]), 0);

    move(players[0], lagrella, ZoneNames::TABLE, ZoneNames::GRAVE);
    ASSERT_EQ(zoneCards(players[0], ZoneNames::TABLE).size(), 1);
    ASSERT_EQ(zoneCards(players[1], ZoneNames::TABLE).size(), 1);
    EXPECT_EQ(offers(players[0]), 1);
    EXPECT_EQ(offers(players[1]), 0);
    EXPECT_EQ(game->getEffectStatics().size(), 0);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    EXPECT_EQ(offer->getOfferedTriggerSvar(), QLatin1String("DBReturn"));

    Server_Card *back = zoneCards(players[0], ZoneNames::TABLE).first();
    const QStringList returned = gamedump::dumpState(game);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(plusCounters(back), 2);
    EXPECT_EQ(plusCounters(zoneCards(players[1], ZoneNames::TABLE).first()), 0);

    // Undo of the trigger restores it; undo of the return withdraws it, exiles both cards again
    // and puts Lagrella back, whose leaving returned them.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(gamedump::firstDifference(returned, gamedump::dumpState(game)).toStdString(), "");
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(offers(players[0]), 0);
    EXPECT_EQ(zoneCards(players[0], ZoneNames::EXILE).size(), 1);
    EXPECT_EQ(zoneCards(players[1], ZoneNames::EXILE).size(), 1);
    ASSERT_EQ(zoneCards(players[0], ZoneNames::TABLE).size(), 1);
    EXPECT_EQ(zoneCards(players[0], ZoneNames::TABLE).first()->getName(), QString("Lagrella, the Magpie"));
    EXPECT_EQ(zoneCards(players[0], ZoneNames::GRAVE).size(), 0);
    EXPECT_EQ(zoneCards(players[1], ZoneNames::TABLE).size(), 0);
}

TEST_F(ChangeZoneReturnUntilTest, TwoTargetsWithOneControllerAreRefused)
{
    startGame();
    if (lagrellaScript.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER";
    }
    Server_Card *first = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *second = put(players[1], "Test Bear", ZoneNames::TABLE);
    enter(players[0], "Lagrella, the Magpie");
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    arrow(players[0], offer, first);
    arrow(players[0], offer, second);
    EXPECT_NE(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(zoneCards(players[1], ZoneNames::TABLE).size(), 2);
    EXPECT_EQ(zoneCards(players[1], ZoneNames::EXILE).size(), 0);
}

TEST_F(ChangeZoneReturnUntilTest, OnlyAnOpponentsCardReturningRaisesNothing)
{
    startGame();
    if (lagrellaScript.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER";
    }
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *lagrella = exileWithLagrella({theirs});
    ASSERT_EQ(zoneCards(players[1], ZoneNames::EXILE).size(), 1);
    move(players[0], lagrella, ZoneNames::TABLE, ZoneNames::GRAVE);
    ASSERT_EQ(zoneCards(players[1], ZoneNames::TABLE).size(), 1);
    EXPECT_EQ(offers(players[0]), 0);
    EXPECT_EQ(offers(players[1]), 0);
}

TEST_F(ChangeZoneReturnUntilTest, PromptPickOfTwoTargetsWithOneControllerIsRefused)
{
    startGame();
    if (lagrellaScript.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER";
    }
    Server_Card *first = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *second = put(players[1], "Test Bear", ZoneNames::TABLE);
    enter(players[0], "Lagrella, the Magpie");
    ASSERT_TRUE(resolveByPrompt({first, second}));
    EXPECT_EQ(zoneCards(players[1], ZoneNames::TABLE).size(), 2);
    EXPECT_EQ(zoneCards(players[1], ZoneNames::EXILE).size(), 0);
}

TEST_F(ChangeZoneReturnUntilTest, PromptPickOfTargetsWithDifferentControllersIsAccepted)
{
    startGame();
    if (lagrellaScript.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER";
    }
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    enter(players[0], "Lagrella, the Magpie");
    ASSERT_TRUE(resolveByPrompt({mine, theirs}));
    EXPECT_EQ(zoneCards(players[0], ZoneNames::EXILE).size(), 1);
    EXPECT_EQ(zoneCards(players[1], ZoneNames::EXILE).size(), 1);
}
