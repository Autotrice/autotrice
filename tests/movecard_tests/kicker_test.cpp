/** @file kicker_test.cpp
 *  @brief Tests for ALT-S3: the payer says in Command_PayCost how many times a spell is kicked and whether to
 *         pay Buyback; CostPayer adds those costs, the spell records the count, `Count$Kicked` / `Count$TimesKicked` and
 *         `Condition$ Kicked` read it, and a bought-back spell returns to hand. A payment without the field leaves it manual. Scripts are made-up cards in Forge syntax.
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bolt", "Name:Test Bolt\nManaCost:U\nTypes:Sorcery\nK:Kicker:1\nA:SP$ Draw | NumCards$ X\nSVar:X:Count$Kicked.3.1\n"},
    {"many", "Name:Test Many\nManaCost:G\nTypes:Instant\nK:Multikicker:1\nA:SP$ Draw | NumCards$ X\nSVar:X:Count$TimesKicked\n"},
    {"buy", "Name:Test Buy\nManaCost:G\nTypes:Sorcery\nK:Buyback:2\nA:SP$ Draw | NumCards$ 1\n"},
    {"cond", "Name:Test Cond\nManaCost:U\nTypes:Sorcery\nK:Kicker:1\nA:SP$ Draw | NumCards$ 1 | SubAbility$ DBMore\nSVar:DBMore:DB$ Draw | NumCards$ 2 | Condition$ Kicked\n"},
    {"sac", "Name:Test Sac\nManaCost:U\nTypes:Sorcery\nK:Kicker:Sac<1/Land>\nA:SP$ Draw | NumCards$ 1\n"},
    {"kcre", "Name:Test Kicked Creature\nManaCost:G\nTypes:Creature Elf\nPT:1/1\nK:Kicker:1\nK:Flash\n"
             "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self+kicked | Execute$ TrigDraw | TriggerDescription$ When this enters, if it was kicked, draw.\n"
             "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
    {"exi", "Name:Test Exile\nManaCost:G\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1 | SubAbility$ DBExile\nSVar:DBExile:DB$ ChangeZone | Origin$ Stack | Destination$ Exile\n\n"},
    {"two", "Name:Test Two\nManaCost:U\nTypes:Instant\nK:Kicker:1:G\nA:SP$ Draw | NumCards$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Marshal's Anthem's shape: multikicker, then an enters trigger returning up to X creature cards, X the times
    // kicked.
    {"marshal", "Name:Test Marshal Anthem\nManaCost:2 W W\nTypes:Enchantment\nK:Multikicker:1 W\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                "Execute$ TrigReturn\n"
                "SVar:TrigReturn:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | TargetMin$ 0 | "
                "TargetMax$ X | ValidTgts$ Creature.YouCtrl\n"
                "SVar:X:Count$TimesKicked\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bolt", "Test Many", "Test Buy", "Test Cond", "Test Cond", "Test Cond", "Test Sac",
                             "Test Two", "Test Kicked Creature", "Test Kicked Creature", "Test Exile", "Test Bear",
                             "Test Bear", "Test Marshal Anthem"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

struct Paid
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_PayCost response;
    bool hasResponse = false;

    [[nodiscard]] bool hasIssueContaining(const char *text) const
    {
        for (const std::string &issue : response.issues()) {
            if (QString::fromStdString(issue).contains(QLatin1String(text))) {
                return true;
            }
        }
        return false;
    }
};

struct Pay
{
    bool preview = false;
    int kicks = -1; ///< times kicked; negative sends none
    bool buyback = false;
    bool hasPayment = false;
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
    QList<int> sources;          ///< card ids to tap (ability 0)
    QList<QString> sourceChoice; ///< one choice per source, empty for none
};

class KickerTest : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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
        game->setActivePhase(3); // FLASH-TIMING: first main phase, so sorcery-speed casts are allowed
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
    }

    static Paid pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges, const Pay &p = {})
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell ? spell->getId() : 12345);
        cmd.set_preview(p.preview);
        if (p.kicks >= 0) {
            cmd.set_kicks(p.kicks);
        }
        if (p.buyback) {
            cmd.set_buyback(true);
        }
        if (p.hasPayment) {
            auto *m = cmd.mutable_payment();
            m->set_w(p.w);
            m->set_u(p.u);
            m->set_b(p.b);
            m->set_r(p.r);
            m->set_g(p.g);
            m->set_c(p.c);
        }
        for (int i = 0; i < p.sources.size(); ++i) {
            auto *source = cmd.add_sources();
            source->set_card_id(p.sources[i]);
            if (!p.sourceChoice.value(i).isEmpty()) {
                source->add_choice(p.sourceChoice[i].toStdString());
            }
        }
        ResponseContainer rc(0);
        Paid result;
        result.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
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

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

/// Casts @p name onto the stack with the given pool and pays it with @p p; returns the spell.
#define CAST(spell, name, p) Server_Card *spell = put(p, name, ZoneNames::STACK); ASSERT_NE(spell, nullptr)

TEST_F(KickerTest, KickerIsChargedOnceRecordedAndReadAtResolve)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Bolt", p);
    setPool(p, "u", 1);
    setPool(p, "g", 1);
    GameEventStorage previewEvents;
    Paid preview = pay(p, spell, previewEvents, Pay{.preview = true, .kicks = 1});
    ASSERT_EQ(preview.code, Response::RespOk);
    EXPECT_EQ(preview.response.cost(), "U 1");
    EXPECT_EQ(preview.response.kicks_paid(), 1);
    EXPECT_EQ(spell->getTimesKicked(), -1) << "a preview records nothing";
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.kicks = 1});
    ASSERT_TRUE(paid.response.paid());
    EXPECT_EQ(pool(p, "u") + pool(p, "g"), 0);
    EXPECT_EQ(spell->getTimesKicked(), 1);
    const int before = handSize(p);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, spell, resolveEvents), Response::RespOk);
    EXPECT_EQ(handSize(p), before + 3) << "Count$Kicked.3.1 read the kick";
}

TEST_F(KickerTest, NotKickedPaysOnlyTheBaseCost)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Bolt", p);
    setPool(p, "u", 1);
    setPool(p, "g", 1);
    GameEventStorage ges;
    ASSERT_TRUE(pay(p, spell, ges, Pay{.kicks = 0}).response.paid());
    EXPECT_EQ(pool(p, "g"), 1);
    EXPECT_EQ(spell->getTimesKicked(), 0);
    const int before = handSize(p);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, spell, resolveEvents), Response::RespOk);
    EXPECT_EQ(handSize(p), before + 1);
}

TEST_F(KickerTest, KickerTwiceIsRefusedAndMultikickerTakesAnyNumber)
{
    startGame();
    Server_Player *p = players[0];
    CAST(bolt, "Test Bolt", p);
    setPool(p, "u", 1);
    setPool(p, "g", 4);
    GameEventStorage ges;
    Paid twice = pay(p, bolt, ges, Pay{.kicks = 2});
    EXPECT_FALSE(twice.response.paid());
    EXPECT_TRUE(twice.hasIssueContaining("kicked once"));
    EXPECT_EQ(pool(p, "g"), 4);
    EXPECT_EQ(bolt->getTimesKicked(), -1);

    CAST(many, "Test Many", p);
    setPool(p, "u", 0);
    setPool(p, "g", 4);
    ASSERT_TRUE(pay(p, many, ges, Pay{.kicks = 3}).response.paid());
    EXPECT_EQ(pool(p, "g"), 0) << "G plus three generic";
    EXPECT_EQ(many->getTimesKicked(), 3);
    const int before = handSize(p);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, many, resolveEvents), Response::RespOk);
    EXPECT_EQ(handSize(p), before + 3);
}

TEST_F(KickerTest, UnreadableOrTwoCostKickersStayManual)
{
    startGame();
    Server_Player *p = players[0];
    CAST(sac, "Test Sac", p);
    setPool(p, "u", 1);
    GameEventStorage ges;
    Paid sacPaid = pay(p, sac, ges, Pay{.kicks = 1});
    EXPECT_FALSE(sacPaid.response.paid());
    EXPECT_EQ(sac->getTimesKicked(), -1);
    CAST(two, "Test Two", p);
    setPool(p, "g", 2);
    Paid twoPaid = pay(p, two, ges, Pay{.kicks = 1});
    EXPECT_FALSE(twoPaid.response.paid());
    EXPECT_TRUE(twoPaid.hasIssueContaining("two kicker costs"));
    EXPECT_EQ(pool(p, "g"), 2);
}

TEST_F(KickerTest, UndoClearsTheKick)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Bolt", p);
    setPool(p, "u", 1);
    setPool(p, "g", 1);
    GameEventStorage ges;
    ASSERT_TRUE(pay(p, spell, ges, Pay{.kicks = 1}).response.paid());
    GameEventStorage undo;
    ASSERT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_EQ(spell->getTimesKicked(), -1);
    EXPECT_FALSE(spell->isBuybackPaid());
    EXPECT_EQ(pool(p, "g"), 1);
}

TEST_F(KickerTest, WithoutTheFieldKickedStaysUnknownAndManual)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Bolt", p);
    setPool(p, "u", 1);
    GameEventStorage ges;
    Paid unknown = pay(p, spell, ges);
    EXPECT_FALSE(unknown.response.paid()) << "without kicks the server can't tell what was meant: pay by hand";
    ASSERT_TRUE(pay(p, spell, ges, Pay{.hasPayment = true, .u = 1}).response.paid());
    EXPECT_EQ(spell->getTimesKicked(), -1);
    const int before = handSize(p);
    GameEventStorage resolveEvents;
    resolve(p, spell, resolveEvents);
    EXPECT_EQ(handSize(p), before) << "an unknown kick leaves the amount manual";
}

TEST_F(KickerTest, KickedConditionRunsOrSkipsTheLink)
{
    startGame();
    Server_Player *p = players[0];
    CAST(kicked, "Test Cond", p);
    setPool(p, "u", 1);
    setPool(p, "g", 1);
    GameEventStorage ges;
    ASSERT_TRUE(pay(p, kicked, ges, Pay{.kicks = 1}).response.paid());
    int before = handSize(p);
    GameEventStorage r1;
    ASSERT_EQ(resolve(p, kicked, r1), Response::RespOk);
    EXPECT_EQ(handSize(p), before + 3);

    CAST(plain, "Test Cond", p);
    setPool(p, "u", 1);
    ASSERT_TRUE(pay(p, plain, ges, Pay{.kicks = 0}).response.paid());
    before = handSize(p);
    GameEventStorage r2;
    ASSERT_EQ(resolve(p, plain, r2), Response::RespOk);
    EXPECT_EQ(handSize(p), before + 1);

    CAST(unknown, "Test Cond", p);
    setPool(p, "u", 1);
    ASSERT_TRUE(pay(p, unknown, ges, Pay{.hasPayment = true, .u = 1}).response.paid());
    before = handSize(p);
    GameEventStorage r3;
    resolve(p, unknown, r3);
    EXPECT_EQ(handSize(p), before) << "kicked is unknown: nothing automated";
    EXPECT_NE(zone(p, ZoneNames::STACK)->getCard(unknown->getId()), nullptr);
}

TEST_F(KickerTest, BuybackReturnsTheSpellToHandAndUndoPutsItBack)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Buy", p);
    setPool(p, "g", 3);
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.buyback = true});
    ASSERT_TRUE(paid.response.paid());
    EXPECT_TRUE(paid.response.buyback_paid());
    EXPECT_EQ(pool(p, "g"), 0) << "G plus the Buyback 2";
    EXPECT_TRUE(spell->isBuybackPaid());
    const int graveBefore = zone(p, ZoneNames::GRAVE)->getCards().size();
    const int handBefore = handSize(p);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, spell, resolveEvents), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), graveBefore);
    bool inHand = false;
    for (const Server_Card *c : zone(p, ZoneNames::HAND)->getCards()) {
        inHand = inHand || c->getName() == QLatin1String("Test Buy");
    }
    EXPECT_TRUE(inHand);
    EXPECT_EQ(handSize(p), handBefore + 2) << "the drawn card and the spell";

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(p, undo), Response::RespOk);
    EXPECT_EQ(handSize(p), handBefore);
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(KickerTest, ASpellThatExilesItselfGoesToExileAndUndoPutsItBack)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Exile", p);
    setPool(p, "g", 1);
    GameEventStorage ges;
    ASSERT_TRUE(pay(p, spell, ges, Pay{.hasPayment = true, .g = 1}).response.paid());
    const int graveBefore = zone(p, ZoneNames::GRAVE)->getCards().size();
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, spell, resolveEvents), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), graveBefore);
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), 0);

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(p, undo), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(KickerTest, WithoutBuybackTheSpellGoesToTheGraveyard)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Buy", p);
    setPool(p, "g", 1);
    GameEventStorage ges;
    ASSERT_TRUE(pay(p, spell, ges, Pay{.hasPayment = true, .g = 1}).response.paid());
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, spell, resolveEvents), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 1);
}

TEST_F(KickerTest, TheKickIsForgottenWhenTheSpellLeavesTheStackAndBattlefield)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Bolt", p);
    setPool(p, "u", 1);
    setPool(p, "g", 1);
    GameEventStorage ges;
    ASSERT_TRUE(pay(p, spell, ges, Pay{.kicks = 1}).response.paid());
    move(p, spell, ZoneNames::STACK, ZoneNames::TABLE);
    EXPECT_EQ(spell->getTimesKicked(), 1);
    move(p, spell, ZoneNames::TABLE, ZoneNames::GRAVE);
    EXPECT_EQ(spell->getTimesKicked(), -1);
}

/// Moves the spell onto the battlefield as a client's Command_MoveCard would, which is what makes enters offers.
static void enterByCommand(Server_Player *p, Server_Card *card)
{
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(p->getPlayerId());
    cmd->set_start_zone(ZoneNames::STACK);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
    cmd->set_target_player_id(p->getPlayerId());
    cmd->set_target_zone(ZoneNames::TABLE);
    cmd->set_x(0);
    cmd->set_y(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->processGameCommand(command, rc, ges), Response::RespOk);
}

static int offerCount(Server_Player *player)
{
    int n = 0;
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        n += card->isOfferedTrigger() ? 1 : 0;
    }
    return n;
}

TEST_F(KickerTest, KickedEntersTriggerOffersOnlyForAKickedSpell)
{
    startGame();
    Server_Player *p = players[0];
    {
        CAST(spell, "Test Kicked Creature", p);
        setPool(p, "g", 2);
        GameEventStorage ges;
        ASSERT_TRUE(pay(p, spell, ges, Pay{.kicks = 1}).response.paid());
        enterByCommand(p, spell);
        EXPECT_EQ(offerCount(p), 1) << "kicked: the trigger is offered";
    }
    {
        Server_Card *plain = put(p, "Test Kicked Creature", ZoneNames::STACK);
        ASSERT_NE(plain, nullptr);
        setPool(p, "g", 1);
        GameEventStorage ges;
        ASSERT_TRUE(pay(p, plain, ges, Pay{.kicks = 0}).response.paid());
        enterByCommand(p, plain);
        EXPECT_EQ(offerCount(p), 1) << "not kicked: no new offer";
    }
}

TEST_F(KickerTest, KickedEntersTriggerStaysSilentWhenKickedIsUnknown)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *byHand = put(p, "Test Kicked Creature", ZoneNames::STACK);
    ASSERT_NE(byHand, nullptr);
    enterByCommand(p, byHand);
    EXPECT_EQ(offerCount(p), 0) << "a spell the server never saw paid is not known to be kicked";
}

// Marshal's Anthem: the enters trigger's TargetMax$ X is Count$TimesKicked, so a kicked cast can return a creature
// card from the graveyard (and the unkicked one cannot target any).
TEST_F(KickerTest, KickedEntersTriggerTargetMaxReadsTimesKicked)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    CAST(spell, "Test Marshal Anthem", p);
    setPool(p, "w", 6);
    GameEventStorage payEvents;
    ASSERT_TRUE(pay(p, spell, payEvents, Pay{.kicks = 1}).response.paid());
    enterByCommand(p, spell);
    Server_Card *offer = nullptr;
    for (Server_Card *card : zone(p, ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offer = card;
        }
    }
    ASSERT_NE(offer, nullptr);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(p->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(offer->getId());
    arrow.set_target_player_id(p->getPlayerId());
    arrow.set_target_zone(ZoneNames::GRAVE);
    arrow.set_target_card_id(bear->getId());
    ResponseContainer rc(0);
    GameEventStorage arrowEvents;
    ASSERT_EQ(p->cmdCreateArrow(arrow, rc, arrowEvents), Response::RespOk);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, offer, resolveEvents), Response::RespOk);
    EXPECT_EQ(bear->getZone(), zone(p, ZoneNames::TABLE)) << "TargetMax$ X read the one kick";
}

} // namespace
