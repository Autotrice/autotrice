/** @file mana_cost_loyalty_mill_test.cpp
 *  @brief Mana abilities whose cost is `AddCounter<N/LOYALTY>`, `Mill<N>` or `PayEnergy<N>`: the cost is paid with the
 *         tap, refused when it can't be paid, and undo puts everything back. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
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
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/color.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"walker", "Name:Test Walker\nManaCost:2 G\nTypes:Planeswalker Test\nLoyalty:3\n"
               "A:AB$ Mana | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | Produced$ G\n"},
    {"minusWalker", "Name:Test Minus Walker\nManaCost:2 R\nTypes:Planeswalker Test\nLoyalty:3\n"
                    "A:AB$ Mana | Cost$ SubCounter<2/LOYALTY> | Planeswalker$ True | Produced$ R\n"},
    {"energy", "Name:Test Energy Land\nTypes:Land\nA:AB$ Mana | Cost$ T PayEnergy<2> | Produced$ R\n"},
    {"miller", "Name:Test Miller\nTypes:Land\nA:AB$ Mana | Cost$ T Mill<2> | Produced$ U\n"},
    {"dualMiller", "Name:Test Dual Miller\nTypes:Land\nA:AB$ Mana | Cost$ T Mill<1> | Produced$ U\n"
                   "A:AB$ Mana | Cost$ T | Produced$ G\n"},
    {"riderMiller", "Name:Test Rider Miller\nTypes:Land\n"
                    "A:AB$ Mana | Cost$ T Mill<1> | Produced$ U | SubAbility$ DBDraw\n"
                    "SVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"domri", "Name:Test Domri\nManaCost:1 R G\nTypes:Legendary Planeswalker Domri\nLoyalty:3\n"
              "A:AB$ Mana | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | Produced$ Combo R G | "
              "AddsKeywords$ Riot | AddsKeywordsValid$ Spell.Creature\n"},
    {"bear", "Name:Test Bear\nManaCost:G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"voidstone", "Name:Test Voidstone\nManaCost:2\nTypes:Enchantment\n"
                  "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card | Destination$ Graveyard | "
                  "ReplaceWith$ Exiled\nSVar:Exiled:DB$ ChangeZone | Origin$ All | Destination$ Exile | "
                  "Defined$ ReplacedCard\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Walker", "Test Minus Walker", "Test Energy Land", "Test Miller", "Test Rider Miller",
                             "Test Dual Miller", "Test Domri", "Test Bear", "Test Bolt", "Test Voidstone"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

class ManaCostLoyaltyMillTest : public ::testing::Test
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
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
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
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

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    struct Tapped
    {
        Response::ResponseCode code;
    };

    static Tapped tap(Server_Player *player,
                      const Server_Card *card,
                      GameEventStorage &ges,
                      int ability = 0,
                      const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
        return result;
    }

    static Response::ResponseCode activate(Server_Player *player,
                                          const Server_Card *card,
                                          GameEventStorage &ges,
                                          int ability = 0,
                                          bool payCost = true)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        cmd.set_pay_cost(payCost);
        ResponseContainer rc(0);
        return player->cmdActivateAbility(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, const Server_Card *token, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(token ? token->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Server_Card *stackTop(Server_Player *player)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    static Server_Card *toStack(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::STACK)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::STACK), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::STACK)->getCards()) {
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

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static QString reasonOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        const auto notices = noticesOf(ges, type);
        return notices.isEmpty() ? QString() : QString::fromStdString(notices.first().reason());
    }
};

int loyalty(const Server_Card *card)
{
    return card->getCounters().value(card->counterIdForType(QStringLiteral("loyalty")), 0);
}

int energy(const Server_Player *player)
{
    for (const Server_Counter *c : player->getCounters()) {
        if (c->getName() == QLatin1String("energy")) {
            return c->getCount();
        }
    }
    return -1;
}

void giveEnergy(Server_Player *player, int amount)
{
    player->addCounter(new Server_Counter(player->newCounterId(), "energy", makeColor(200, 200, 50), 20, amount));
}

int zoneSize(Server_Player *player, const char *name)
{
    return int(player->getZones().value(name)->getCards().size());
}

QStringList reasons(const char *cost, const char *extra = "")
{
    const auto face =
        rules::CardScript::parse(QStringLiteral("Name:N\nTypes:Land\nA:AB$ Mana | Cost$ ") + QString::fromLatin1(cost) +
                                 QStringLiteral(" | Produced$ G") + QString::fromLatin1(extra) + QStringLiteral("\n"))
            .faces[0];
    return rules::manaAbilityReasons(face, 0);
}

TEST(ManaCostLoyaltyMillParseTest, FixedFormsAreRunAndTheRestStayManual)
{
    EXPECT_TRUE(reasons("AddCounter<1/LOYALTY> | Planeswalker$ True").isEmpty());
    EXPECT_TRUE(reasons("AddCounter<2/LOYALTY>").isEmpty());
    EXPECT_TRUE(reasons("T Mill<1>").isEmpty());
    EXPECT_TRUE(reasons("T PayEnergy<1>").isEmpty());
    EXPECT_TRUE(reasons("T Mill<X>").size() == 1);
    EXPECT_FALSE(reasons("T PayEnergy<X>").isEmpty());
    // automated by #1800 (MANA-BATTERY): a fixed counter of another type put on the source is paid too; X is not.
    EXPECT_TRUE(reasons("AddCounter<1/CHARGE>").isEmpty());
    EXPECT_FALSE(reasons("AddCounter<X/CHARGE>").isEmpty());
    EXPECT_FALSE(reasons("AddCounter<X/LOYALTY>").isEmpty());
    EXPECT_TRUE(reasons("SubCounter<2/LOYALTY> | Planeswalker$ True").isEmpty());
    EXPECT_FALSE(reasons("SubCounter<X/LOYALTY>").isEmpty());
    EXPECT_FALSE(reasons("SubCounter<1/LOYALTY> Sac<1/CARDNAME>").isEmpty());
    EXPECT_FALSE(reasons("T Mill<1> Sac<1/CARDNAME>").isEmpty());
    EXPECT_FALSE(reasons("AddCounter<1/LOYALTY> SubCounter<1/CHARGE>").isEmpty());
}

TEST_F(ManaCostLoyaltyMillTest, LoyaltyGainIsPaidOncePerTurnAndUndoes)
{
    startGame();
    Server_Card *walker = put(players[0], "Test Walker");
    ASSERT_TRUE(walker->setCounterByType(QStringLiteral("loyalty"), 3, nullptr));
    // CR 605.1a: a loyalty ability that adds mana goes on the stack instead of running through TapForMana.
    GameEventStorage ges;
    ASSERT_EQ(activate(players[0], walker, ges), Response::RespOk);
    EXPECT_EQ(loyalty(walker), 4);
    EXPECT_EQ(pool(players[0], "g"), 0);
    EXPECT_FALSE(walker->getTapped()) << "the cost has no {T}";
    Server_Card *token = stackTop(players[0]);
    ASSERT_NE(token, nullptr);

    GameEventStorage again;
    EXPECT_EQ(activate(players[0], walker, again), Response::RespContextError);
    EXPECT_TRUE(reasonOf(again, Event_GameLogNotice::RESOLVE_REFUSED).contains(QStringLiteral("loyalty ability")));
    EXPECT_EQ(loyalty(walker), 4) << "one loyalty ability a turn";
    EXPECT_EQ(pool(players[0], "g"), 0);

    GameEventStorage resolved;
    ASSERT_EQ(resolve(players[0], token, resolved), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);

    GameEventStorage undoRes;
    ASSERT_EQ(undoResolve(players[0], undoRes), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 0);
    EXPECT_EQ(loyalty(walker), 4);

    GameEventStorage undoAct;
    ASSERT_EQ(undoMana(players[0], undoAct), Response::RespOk);
    EXPECT_EQ(loyalty(walker), 3);
    EXPECT_EQ(pool(players[0], "g"), 0);

    GameEventStorage redo;
    EXPECT_EQ(activate(players[0], walker, redo), Response::RespOk) << "undo gave the turn's activation back";
    EXPECT_EQ(loyalty(walker), 4);
}

TEST_F(ManaCostLoyaltyMillTest, LoyaltyLossIsPaidRefusedWhenItWouldEmptyAndUndoes)
{
    startGame();
    Server_Card *walker = put(players[0], "Test Minus Walker");
    ASSERT_TRUE(walker->setCounterByType(QStringLiteral("loyalty"), 3, nullptr));
    GameEventStorage ges;
    ASSERT_EQ(activate(players[0], walker, ges), Response::RespOk);
    EXPECT_EQ(loyalty(walker), 1);
    EXPECT_EQ(pool(players[0], "r"), 0);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(players[0], stackTop(players[0]), resolved), Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 1);

    GameEventStorage undoRes;
    ASSERT_EQ(undoResolve(players[0], undoRes), Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 0);
    GameEventStorage undoAct;
    ASSERT_EQ(undoMana(players[0], undoAct), Response::RespOk);
    EXPECT_EQ(loyalty(walker), 3);
    EXPECT_EQ(pool(players[0], "r"), 0);

    // CR 606.6: short loyalty is refused without changing anything.
    ASSERT_TRUE(walker->setCounterByType(QStringLiteral("loyalty"), 1, nullptr));
    GameEventStorage shortGes;
    EXPECT_EQ(activate(players[0], walker, shortGes), Response::RespContextError);
    EXPECT_TRUE(reasonOf(shortGes, Event_GameLogNotice::RESOLVE_REFUSED).contains(QStringLiteral("loyalty")));
    EXPECT_EQ(loyalty(walker), 1) << "a refusal changes nothing";
    EXPECT_EQ(pool(players[0], "r"), 0);

    // Exact loyalty is allowed on the stack path and resolves to add mana.
    ASSERT_TRUE(walker->setCounterByType(QStringLiteral("loyalty"), 2, nullptr));
    GameEventStorage exact;
    ASSERT_EQ(activate(players[0], walker, exact), Response::RespOk);
    EXPECT_EQ(loyalty(walker), 0);
    GameEventStorage exactRes;
    ASSERT_EQ(resolve(players[0], stackTop(players[0]), exactRes), Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 1);
}

TEST_F(ManaCostLoyaltyMillTest, DomriPlusOneAddsRiotManaForCreatureSpellsAndUndoes)
{
    startGame();
    game->setActivePlayer(players[0]->getPlayerId());
    game->setActivePhase(3); // first main phase, empty stack
    const auto domriLookup = server.library.find(QStringLiteral("Test Domri"));
    ASSERT_NE(domriLookup.script, nullptr);
    EXPECT_TRUE(rules::manaAbilities(domriLookup.script->faces[domriLookup.face]).isEmpty());
    const rules::FaceSupport support = rules::checkSupport(domriLookup.script->faces[domriLookup.face]);
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << support.abilities[0].reasons.join(',').toStdString();

    // Activate Domri +1, resolve picking green, and pay for a creature spell: it gets Riot permanently.
    Server_Card *domri = put(players[0], "Test Domri");
    ASSERT_TRUE(domri->setCounterByType(QStringLiteral("loyalty"), 3, nullptr));
    ResponseContainer rcPickG(0);
    GameEventStorage act;
    ASSERT_EQ(activate(players[0], domri, act), Response::RespOk);
    EXPECT_EQ(loyalty(domri), 4);
    GameEventStorage res;
    ASSERT_EQ(resolve(players[0], stackTop(players[0]), res), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    Command_PromptResponse pickG;
    pickG.set_prompt_id(game->getPendingResolve()->promptId);
    pickG.add_option(1); // R G: pick green
    GameEventStorage pickedG;
    ASSERT_EQ(players[0]->cmdPromptResponse(pickG, rcPickG, pickedG), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
    ASSERT_EQ(players[0]->restrictedMana().provenance().size(), 1);
    EXPECT_EQ(players[0]->restrictedMana().provenance().first().keywords, QStringList{"Riot"});
    EXPECT_TRUE(game->getStackOrder().isEmpty());

    Server_Card *bear = toStack(players[0], "Test Bear");
    Command_PayCost payBear;
    payBear.set_card_id(bear->getId());
    ResponseContainer rcBear(0);
    GameEventStorage paidBear;
    ASSERT_EQ(players[0]->cmdPayCost(payBear, rcBear, paidBear), Response::RespOk);
    EXPECT_EQ(game->eotKeywordsOf(players[0]->getPlayerId(), bear->getId()), QStringList{"Riot"});
    bool permanent = false;
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.targetCardId == bear->getId() && buff.addKeywords.contains(QStringLiteral("Riot"))) {
            permanent = buff.duration.kind == serverrules::Duration::Kind::Permanent;
        }
    }
    EXPECT_TRUE(permanent) << "no AddsKeywordsUntil$: Riot stays";

    // Spending Domri's mana on a non-creature spell grants no keyword.
    domri->undoLoyaltyAct(0);
    GameEventStorage act2;
    ASSERT_EQ(activate(players[0], domri, act2), Response::RespOk);
    GameEventStorage res2;
    ASSERT_EQ(resolve(players[0], stackTop(players[0]), res2), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    Command_PromptResponse pickR;
    pickR.set_prompt_id(game->getPendingResolve()->promptId);
    pickR.add_option(0); // red
    ResponseContainer rcPickR(0);
    GameEventStorage pickedR;
    ASSERT_EQ(players[0]->cmdPromptResponse(pickR, rcPickR, pickedR), Response::RespOk);
    Server_Card *bolt = toStack(players[0], "Test Bolt");
    Command_PayCost payBolt;
    payBolt.set_card_id(bolt->getId());
    ResponseContainer rcBolt(0);
    GameEventStorage paidBolt;
    ASSERT_EQ(players[0]->cmdPayCost(payBolt, rcBolt, paidBolt), Response::RespOk);
    EXPECT_TRUE(game->eotKeywordsOf(players[0]->getPlayerId(), bolt->getId()).isEmpty());

    // Undo removes both the floating mana and its provenance lot, then gives back the loyalty.
    domri->undoLoyaltyAct(0);
    GameEventStorage act3;
    ASSERT_EQ(activate(players[0], domri, act3), Response::RespOk);
    EXPECT_EQ(loyalty(domri), 6);
    GameEventStorage res3;
    ASSERT_EQ(resolve(players[0], stackTop(players[0]), res3), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    Command_PromptResponse pickUndo;
    pickUndo.set_prompt_id(game->getPendingResolve()->promptId);
    pickUndo.add_option(1);
    ResponseContainer rcPickUndo(0);
    GameEventStorage pickedUndo;
    ASSERT_EQ(players[0]->cmdPromptResponse(pickUndo, rcPickUndo, pickedUndo), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
    ASSERT_EQ(players[0]->restrictedMana().provenance().size(), 1);

    GameEventStorage undoRes;
    ASSERT_EQ(undoResolve(players[0], undoRes), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 0);
    EXPECT_TRUE(players[0]->restrictedMana().provenance().isEmpty());
    GameEventStorage undoAct;
    ASSERT_EQ(undoMana(players[0], undoAct), Response::RespOk);
    EXPECT_EQ(loyalty(domri), 5);
}

TEST_F(ManaCostLoyaltyMillTest, EnergyIsPaidAndRefusedWhenShort)
{
    startGame();
    Server_Card *land = put(players[0], "Test Energy Land");
    GameEventStorage none;
    EXPECT_EQ(tap(players[0], land, none).code, Response::RespContextError);
    EXPECT_FALSE(land->getTapped()) << "no energy counter at all";
    EXPECT_TRUE(reasonOf(none, Event_GameLogNotice::MANA_REFUSED).contains(QStringLiteral("0 energy")));

    giveEnergy(players[0], 1);
    GameEventStorage one;
    EXPECT_EQ(tap(players[0], land, one).code, Response::RespContextError);
    EXPECT_TRUE(reasonOf(one, Event_GameLogNotice::MANA_REFUSED).contains(QStringLiteral("1 energy")));
    EXPECT_FALSE(land->getTapped());
    EXPECT_EQ(energy(players[0]), 1);
    EXPECT_EQ(pool(players[0], "r"), 0);

    players[0]->getCounters().value(players[0]->getCounters().lastKey())->setCount(5);
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], land, ges).code, Response::RespOk);
    EXPECT_TRUE(land->getTapped());
    EXPECT_EQ(energy(players[0]), 3);
    EXPECT_EQ(pool(players[0], "r"), 1);

    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_FALSE(land->getTapped());
    EXPECT_EQ(energy(players[0]), 5);
    EXPECT_EQ(pool(players[0], "r"), 0);
}

TEST_F(ManaCostLoyaltyMillTest, MillMovesTheTopCardsAndUndoPutsThemBack)
{
    startGame();
    Server_Card *land = put(players[0], "Test Miller");
    const int deckBefore = zoneSize(players[0], ZoneNames::DECK);
    const int graveBefore = zoneSize(players[0], ZoneNames::GRAVE);
    ASSERT_GE(deckBefore, 2);
    const QString top = zone(players[0], ZoneNames::DECK)->getCards().at(0)->getName();
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], land, ges).code, Response::RespOk);
    EXPECT_TRUE(land->getTapped());
    EXPECT_EQ(zoneSize(players[0], ZoneNames::DECK), deckBefore - 2);
    EXPECT_EQ(zoneSize(players[0], ZoneNames::GRAVE), graveBefore + 2);
    EXPECT_EQ(pool(players[0], "u"), 1);

    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_FALSE(land->getTapped());
    EXPECT_EQ(zoneSize(players[0], ZoneNames::DECK), deckBefore);
    EXPECT_EQ(zoneSize(players[0], ZoneNames::GRAVE), graveBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().at(0)->getName(), top);
    EXPECT_EQ(pool(players[0], "u"), 0);
}

TEST_F(ManaCostLoyaltyMillTest, MillIsRefusedWithAShortLibraryAndNothingChanges)
{
    startGame();
    Server_Card *land = put(players[0], "Test Miller");
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    Server_CardZone *grave = zone(players[0], ZoneNames::GRAVE);
    while (deck->getCards().size() > 1) {
        CardToMove top;
        top.set_card_id(0);
        GameEventStorage move;
        ASSERT_EQ(players[0]->moveCard(move, deck, {&top}, grave, 0, 0), Response::RespOk);
    }
    const int graveBefore = int(grave->getCards().size());
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], land, ges).code, Response::RespContextError);
    EXPECT_TRUE(reasonOf(ges, Event_GameLogNotice::MANA_REFUSED).contains(QStringLiteral("library has 1 cards")));
    // A player who can't pay is a plain refusal, not an unmodelled shape: nothing goes to the gap log.
    EXPECT_TRUE(game->gapRecorder().snapshot().gaps.isEmpty());
    EXPECT_FALSE(land->getTapped());
    EXPECT_EQ(int(deck->getCards().size()), 1);
    EXPECT_EQ(int(grave->getCards().size()), graveBefore);
    EXPECT_EQ(pool(players[0], "u"), 0);
}

// Pin (review-G5): a replacement that sends the milled cards elsewhere (a graveyard-to-exile line) refuses the tap,
// and nothing is milled, tapped or added.
TEST_F(ManaCostLoyaltyMillTest, MillIsRefusedWhenAReplacementChangesWhereTheCardsGo)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Voidstone"), nullptr);
    Server_Card *land = put(players[0], "Test Miller");
    const int deckBefore = zoneSize(players[0], ZoneNames::DECK);
    const int graveBefore = zoneSize(players[0], ZoneNames::GRAVE);
    const int exileBefore = zoneSize(players[0], ZoneNames::EXILE);
    GameEventStorage ges;
    EXPECT_NE(tap(players[0], land, ges).code, Response::RespOk);
    EXPECT_TRUE(reasonOf(ges, Event_GameLogNotice::MANA_REFUSED).contains(QStringLiteral("changes where cards go")));
    EXPECT_FALSE(land->getTapped());
    EXPECT_EQ(zoneSize(players[0], ZoneNames::DECK), deckBefore);
    EXPECT_EQ(zoneSize(players[0], ZoneNames::GRAVE), graveBefore);
    EXPECT_EQ(zoneSize(players[0], ZoneNames::EXILE), exileBefore);
    EXPECT_EQ(pool(players[0], "u"), 0);
}

TEST_F(ManaCostLoyaltyMillTest, MillWithARiderStaysManual)
{
    startGame();
    Server_Card *land = put(players[0], "Test Rider Miller");
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], land, ges).code, Response::RespFunctionNotAllowed);
    EXPECT_TRUE(reasonOf(ges, Event_GameLogNotice::MANA_REFUSED).contains(QStringLiteral("extra effect")));
    EXPECT_EQ(game->gapRecorder().snapshot().gaps.size(), 1) << "the unmodelled rider is a gap";
    EXPECT_FALSE(land->getTapped());
    EXPECT_EQ(pool(players[0], "u"), 0);
}

TEST_F(ManaCostLoyaltyMillTest, AutomationOffLeavesTheCostsToThePlayer)
{
    startGame(false);
    Server_Card *land = put(players[0], "Test Energy Land");
    giveEnergy(players[0], 4);
    GameEventStorage ges;
    tap(players[0], land, ges);
    EXPECT_EQ(energy(players[0]), 4);
    EXPECT_EQ(pool(players[0], "r"), 0);
}

TEST_F(ManaCostLoyaltyMillTest, AutoPayerNeverOffersASourceWithAnExtraCost)
{
    startGame();
    Server_Card *walker = put(players[0], "Test Walker");
    Server_Card *energyLand = put(players[0], "Test Energy Land");
    Server_Card *miller = put(players[0], "Test Miller");
    Server_Card *forest = put(players[0], "Forest");
    ASSERT_TRUE(walker->setCounterByType(QStringLiteral("loyalty"), 3, nullptr));
    giveEnergy(players[0], 5); // affordable, so only the exclusion keeps them out

    const QList<ManaSource> offered = ManaTapper(game, players[0], server.library).sources();
    bool sawForest = false;
    for (const ManaSource &source : offered) {
        EXPECT_NE(source.cardId, walker->getId());
        EXPECT_NE(source.cardId, energyLand->getId());
        EXPECT_NE(source.cardId, miller->getId());
        sawForest = sawForest || source.cardId == forest->getId();
    }
    EXPECT_TRUE(sawForest) << "a plain tap source is still offered";
}

TEST_F(ManaCostLoyaltyMillTest, TapAnyPrefersThePlainAbilityOverOneWithAnExtraCost)
{
    startGame();
    Server_Card *dual = put(players[0], "Test Dual Miller");
    const int graveBefore = zoneSize(players[0], ZoneNames::GRAVE);
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], dual, ges, -1).code, Response::RespOk);
    EXPECT_TRUE(dual->getTapped());
    EXPECT_EQ(pool(players[0], "g"), 1) << "the plain ability ran";
    EXPECT_EQ(pool(players[0], "u"), 0);
    EXPECT_EQ(zoneSize(players[0], ZoneNames::GRAVE), graveBefore) << "nothing was milled";
}

} // namespace
