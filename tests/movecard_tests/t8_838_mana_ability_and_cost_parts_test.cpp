/** @file t8_838_mana_ability_and_cost_parts_test.cpp
 *  @brief t8-838: a trigger's Cost$ Forage (sacrifice a Food, or exile three cards from your graveyard) is read and
 *         paid; payment and undo are one unit. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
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
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>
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

/// A permanent whose trigger fires when an opponent draws: "AB$ GainLife | Cost$ <cost>" with a SubAbility, so a run
/// of the whole chain gains 3 + 2 = 5 life.
#define COST_WATCHER(path, name, cost, extra)                                                                          \
    {                                                                                                                  \
        path, "Name:" name "\nManaCost:3 W\nTypes:Artifact\n"                                                          \
              "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigA" extra "\n"         \
              "SVar:TrigA:AB$ GainLife | Cost$ " cost " | LifeAmount$ 3 | SubAbility$ DBMore\n"                        \
              "SVar:DBMore:DB$ GainLife | LifeAmount$ 2\n"                                                             \
    }

/// G9c: like COST_WATCHER, but the cost's amount is the SVar X (@p expr) and the first link gains X life.
#define COST_WATCHER_X(path, name, cost, expr)                                                                         \
    {                                                                                                                  \
        path, "Name:" name "\nManaCost:3 W\nTypes:Artifact\n"                                                          \
              "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigA\n"                  \
              "SVar:TrigA:AB$ GainLife | Cost$ " cost " | LifeAmount$ X | SubAbility$ DBMore\n"                        \
              "SVar:DBMore:DB$ GainLife | LifeAmount$ 2\n"                                                             \
              "SVar:X:" expr "\n"                                                                                      \
    }

const char *kScripts[][2] = {
    {"food", "Name:Test Food\nManaCost:1\nTypes:Artifact Food\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"forage", "Name:Test Forage\nManaCost:3 W\nTypes:Artifact\n"
               "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigA\n"
               "SVar:TrigA:AB$ GainLife | Cost$ Forage | LifeAmount$ 3 | SubAbility$ DBMore\n"
               "SVar:DBMore:DB$ GainLife | LifeAmount$ 2\n"},
    // The shapes Forage cards print: an optional enters trigger whose AB$ costs Forage (Bushy Bodyguard, Treetop
    // Sentries) and one whose ImmediateTrigger costs it (Curious Forager).
    {"bodyguard", "Name:Test Bodyguard\nManaCost:2 G\nTypes:Creature Squirrel\nPT:2/2\n"
                  "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                  "Execute$ TrigPutCounter | OptionalDecider$ You\n"
                  "SVar:TrigPutCounter:AB$ PutCounter | Cost$ Forage | CounterType$ P1P1 | CounterNum$ 2\n"},
    {"sentries", "Name:Test Sentries\nManaCost:2 G\nTypes:Creature Squirrel\nPT:2/2\n"
                 "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                 "Execute$ TrigDraw\nSVar:TrigDraw:AB$ Draw | Cost$ Forage | NumCards$ 1\n"},
    {"foragerimm", "Name:Test Forager\nManaCost:2 G\nTypes:Creature Squirrel\nPT:2/2\n"
                   "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                   "Execute$ TrigImm\n"
                   "SVar:TrigImm:AB$ ImmediateTrigger | Cost$ Forage | Execute$ TrigDrawIt\n"
                   "SVar:TrigDrawIt:DB$ Draw | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Forage", "main");
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Food", "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ForageCostTest : public ::testing::Test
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

    int lifeOf(Server_Player *player) const
    {
        return player->getCounters().value(0)->getCount();
    }

    /// Gives @p player one mana of each type in @p types (WUBRGC letters) and returns their counter ids.
    QList<int> giveMana(Server_Player *player, const QString &types)
    {
        QList<int> ids;
        for (const QChar type : types) {
            const int id = ManaTapper::counterIdFor(player, type);
            EXPECT_GE(id, 0);
            if (id >= 0) {
                EXPECT_TRUE(player->getCounters().value(id)->setCount(1));
                ids.append(id);
            }
        }
        return ids;
    }

    int manaOf(Server_Player *player, QChar type) const
    {
        const int id = ManaTapper::counterIdFor(player, type);
        return id < 0 ? 0 : player->getCounters().value(id)->getCount();
    }

    int count(Server_Player *p, const char *zoneName, const QString &name) const
    {
        int n = 0;
        for (const Server_Card *c : zone(p, zoneName)->getCards()) {
            n += c->getName() == name ? 1 : 0;
        }
        return n;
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

    Response::ResponseCode drawCmd(Server_Player *player, int number)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(number);
        return send(player, command);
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
        GameEventStorage ges;
        ResponseContainer rc2(0);
        const Response::ResponseCode code = responder->cmdPromptResponse(response, rc2, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Answers a number prompt (PickAmounts) with @p amount for its one option.
    Response::ResponseCode answerAmount(int amount)
    {
        const PendingResolve *pending = game->getPendingResolve();
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        response.add_amount(amount);
        auto *responder = qobject_cast<Server_Player *>(game->getPlayers().value(pending->responderId));
        GameEventStorage ges;
        ResponseContainer rc2(0);
        const Response::ResponseCode code = responder->cmdPromptResponse(response, rc2, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Answers every question left with the first option (the picks of a cost paid through its own effect link).
    void finish()
    {
        for (int guard = 0; guard < 6 && game->getPendingResolve() != nullptr; ++guard) {
            ASSERT_EQ(answer({0}), Response::RespOk);
        }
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

    /// Gives @p p an "Energy" counter holding @p amount.
    void giveEnergy(Server_Player *p, int amount)
    {
        Command_CreateCounter create;
        create.set_counter_name("Energy");
        create.mutable_counter_color()->set_r(1);
        create.mutable_counter_color()->set_g(1);
        create.mutable_counter_color()->set_b(1);
        create.set_radius(20);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(p->cmdCreateCounter(create, rc, ges), Response::RespOk);
        ASSERT_TRUE(p->getCounters().value(energyId(p))->setCount(amount));
    }

    static int energyId(Server_Player *p)
    {
        for (const Server_Counter *counter : p->getCounters()) {
            if (counter->getName().compare(QLatin1String("energy"), Qt::CaseInsensitive) == 0) {
                return counter->getId();
            }
        }
        return -1;
    }

    int energyOf(Server_Player *p) const
    {
        const int id = energyId(p);
        return id < 0 ? 0 : p->getCounters().value(id)->getCount();
    }

    void undoOne()
    {
        Command_UndoResolve undo;
        GameEventStorage ges;
        ResponseContainer rc2(0);
        EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, ges), Response::RespOk);
    }

    /// The watcher is on the table with the trigger offered: player 1 drew, so player 0 holds the offer.
    Server_Card *watcher()
    {
        Server_Card *card = place(players[0], QStringLiteral("Test Forage"), ZoneNames::TABLE);
        EXPECT_EQ(drawCmd(players[1], 1), Response::RespOk);
        EXPECT_EQ(offers(players[0]).size(), 1);
        return card;
    }

    void resolveAndPay()
    {
        ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
        ASSERT_NE(game->getPendingResolve(), nullptr) << "the cost is asked";
        ASSERT_EQ(answer({0}), Response::RespOk);
        finish();
        EXPECT_EQ(game->getPendingResolve(), nullptr);
    }
};

} // namespace

TEST(ForageCostSupportTest, ForageIsReadAsAPayableTriggerCost)
{
    rules::CardScriptLibrary library;
    for (const auto &[path, text] : kScripts) {
        library.addScript(path, text);
    }
    for (const char *name : {"Test Forage", "Test Bodyguard", "Test Sentries", "Test Forager"}) {
        const auto script = library.find(QString::fromLatin1(name)).script;
        ASSERT_NE(script, nullptr) << name;
        const rules::FaceSupport support = rules::checkSupport(script->faces.first());
        ASSERT_FALSE(support.abilities.isEmpty()) << name;
        for (const rules::AbilitySupport &ab : support.abilities) {
            EXPECT_TRUE(ab.reasons.isEmpty()) << name << ": " << ab.reasons.join(QLatin1Char(',')).toStdString();
        }
    }
}

TEST_F(ForageCostTest, SacrificingAFoodPaysAndUndoesAsOneUnit)
{
    startGame();
    place(players[0], QStringLiteral("Test Food"), ZoneNames::TABLE);
    watcher();
    const int life = lifeOf(players[0]);
    resolveAndPay();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Test Food")), 0);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, QStringLiteral("Test Food")), 1);
    EXPECT_EQ(lifeOf(players[0]), life + 5);
    undoOne();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Test Food")), 1);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(ForageCostTest, ExilingThreeGraveyardCardsPaysAndUndoesAsOneUnit)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        place(players[0], QStringLiteral("Forest"), ZoneNames::GRAVE);
    }
    watcher();
    const int life = lifeOf(players[0]);
    resolveAndPay();
    EXPECT_EQ(int(zone(players[0], ZoneNames::GRAVE)->getCards().size()), 0);
    EXPECT_EQ(int(zone(players[0], ZoneNames::EXILE)->getCards().size()), 3);
    EXPECT_EQ(lifeOf(players[0]), life + 5);
    undoOne();
    EXPECT_EQ(int(zone(players[0], ZoneNames::GRAVE)->getCards().size()), 3);
    EXPECT_EQ(int(zone(players[0], ZoneNames::EXILE)->getCards().size()), 0);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(ForageCostTest, BothPaymentsAvailableLetThePayerChoose)
{
    startGame();
    place(players[0], QStringLiteral("Test Food"), ZoneNames::TABLE);
    for (int i = 0; i < 3; ++i) {
        place(players[0], QStringLiteral("Forest"), ZoneNames::GRAVE);
    }
    watcher();
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer({0}), Response::RespOk); // pay
    ASSERT_NE(game->getPendingResolve(), nullptr) << "which payment is asked";
    ASSERT_EQ(answer({1}), Response::RespOk); // the second option: exile three cards
    finish();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Test Food")), 1) << "the Food stays";
    EXPECT_EQ(int(zone(players[0], ZoneNames::EXILE)->getCards().size()), 3);
}

TEST_F(ForageCostTest, NothingToForageIsDeclinedWithoutQuestion)
{
    startGame();
    place(players[0], QStringLiteral("Forest"), ZoneNames::GRAVE);
    watcher();
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    finish();
    EXPECT_EQ(lifeOf(players[0]), life) << "can't pay: the effect does not run";
    EXPECT_EQ(int(zone(players[0], ZoneNames::GRAVE)->getCards().size()), 1);
}

TEST_F(ForageCostTest, DecliningKeepsTheFood)
{
    startGame();
    place(players[0], QStringLiteral("Test Food"), ZoneNames::TABLE);
    watcher();
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer({1}), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Test Food")), 1);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST(ForageCostSupportTest, ForagePromptTextNamesTheCost)
{
    const rules::ScriptAbility link =
        rules::UnlessSpec::fromTriggerCost(rules::ScriptAbility::parse(QStringLiteral("AB$ Draw | Cost$ Forage")));
    const rules::UnlessSpec spec = rules::UnlessSpec::parse(link, nullptr);
    ASSERT_TRUE(spec.isSupported());
    const QString text = spec.partText();
    EXPECT_FALSE(text.isEmpty());
    EXPECT_TRUE(text.contains(QStringLiteral("Food"))) << text.toStdString();
    EXPECT_TRUE(text.contains(QStringLiteral("graveyard"))) << text.toStdString();
}
