/** @file reducecost_amount_test.cpp
 *  @brief Computed ReduceCost amounts: commander casts, counts across zones and the source's own numbers.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cast_restriction.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/spell_ability_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// (grouped suite: its RNG_Abstract *rng comes from the shared test main)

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
    {"leader", "Name:Test Leader\nManaCost:5 W\nTypes:Legendary Creature Human\nPT:2/2\n"},
    {"charm", "Name:Test Charm\nManaCost:5 W\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"font", "Name:Test Font\nManaCost:3\nTypes:Artifact\n"
             "S:Mode$ ReduceCost | ValidCard$ Instant | Type$ Spell | Activator$ You | Amount$ X\n"
             "SVar:X:Count$TotalCommanderCastFromCommandZone\n"},
    {"unbound", "Name:Test Unbound\nManaCost:3\nTypes:Enchantment\n"
                "S:Mode$ ReduceCost | ValidCard$ Card.IsCommander+YouOwn | Type$ Spell | Amount$ X\n"
                "SVar:X:Count$CommanderCastFromCommandZone\n"},
    {"husk", "Name:Test Husk\nManaCost:6 B\nTypes:Creature Insect\nPT:4/4\n"
             "S:Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ X | EffectZone$ All\n"
             "SVar:X:Count$ValidGraveyard,Exile Creature.YouOwn\n"},
    {"dismiss", "Name:Test Dismissal\nManaCost:4 U\nTypes:Instant\n"
                "S:Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ X | EffectZone$ All\n"
                "SVar:X:Count$ValidBattlefield,Hand Artifact.YouCtrl\n"},
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\n"},
    {"oiled", "Name:Test Oiled\nManaCost:1\nTypes:Creature Phyrexian\nPT:3/3\n"
              "S:Mode$ ReduceCost | ValidCard$ Instant | Type$ Spell | Activator$ You | Amount$ X\n"
              "SVar:X:Count$CardPower\n"},
    // COST-EFFECT: an Effect hosting the cost statics (Boon: the next creature costs {1} less this turn; Tax:
    // opponents' spells cost {1} more; Once: only the first spell, which the server can't count yet).
    {"boon", "Name:Test Boon\nManaCost:U\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ Cheap | Duration$ EOT\n"
             "SVar:Cheap:Mode$ ReduceCost | ValidCard$ Creature | Type$ Spell | Activator$ You | Amount$ 1\n"},
    {"tax", "Name:Test Tax\nManaCost:U\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ Dear | Duration$ EOT\n"
            "SVar:Dear:Mode$ RaiseCost | ValidCard$ Card | Type$ Spell | Activator$ Opponent | Amount$ 2\n"},
    {"fastforward", "Name:Test Fast Forward\nManaCost:3 R\nTypes:Sorcery\n"
                    "S:Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ X | EffectZone$ All\n"
                    "SVar:X:PlayerCountPropertyYou$OpponentsAttackedThisTurn\n"},
    // "costs {1} less to cast for each counter among players and permanents" (Lumbering Megasloth's shape).
    {"sloth", "Name:Test Sloth\nManaCost:10 G G\nTypes:Creature Sloth\nPT:8/8\n"
              "S:Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ X | EffectZone$ All\n"
              "SVar:X:SVar$Y/Plus.Z\n"
              "SVar:Y:Count$Valid Card.Permanent$CardCounters.ALL\n"
              "SVar:Z:PlayerCountPlayers$Counters.ALL\n"},
    // An ability whose ReduceCost$ counts a player counter.
    {"counterfont", "Name:Test Counter Font\nManaCost:3\nTypes:Artifact\n"
                    "A:AB$ Draw | Cost$ 5 T | NumCards$ 1 | ReduceCost$ X\n"
                    "SVar:X:Count$YourCountersPoison\n"},
    // #3594: the same with rad counters (Mariposa Military Base's shape).
    {"radfont", "Name:Test Rad Font\nManaCost:3\nTypes:Artifact\n"
                "A:AB$ Draw | Cost$ 5 T | NumCards$ 1 | ReduceCost$ X\n"
                "SVar:X:Count$YourCountersRAD\n"},
    // #2296: "costs {2} less if you were the starting player" and "{1} less for each turn you've taken".
    {"opener", "Name:Test Opener\nManaCost:4 R\nTypes:Sorcery\n"
               "S:Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ X | EffectZone$ All\n"
               "SVar:X:Count$StartingPlayer.2.0\n"},
    {"veteran", "Name:Test Veteran\nManaCost:4 R\nTypes:Sorcery\n"
                "S:Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ X | EffectZone$ All\n"
                "SVar:X:Count$YourTurns\n"},
    // #2296: "costs {1} less at night" and "{2} less during your main phase".
    {"nocturne", "Name:Test Nocturne\nManaCost:4 R\nTypes:Sorcery\n"
                 "S:Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ X | EffectZone$ All\n"
                 "SVar:X:Count$Night.1.0\n"},
    {"zenith", "Name:Test Zenith\nManaCost:4 R\nTypes:Sorcery\n"
               "S:Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ X | EffectZone$ All\n"
               "SVar:X:Count$InOwnMainPhase.2.0\n"},
    // `ValidTarget$Spell.Creature`: only a creature spell, not a creature permanent.
    {"dispute", "Name:Test Dispute\nManaCost:4 U\nTypes:Instant\n"
                "S:Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 2 | ValidTarget$Spell.Creature | "
                "EffectZone$ All\n"},
    // Trinisphere (SetCost RaiseTo$ True): each spell costs at least {3}.
    {"sphere", "Name:Test Sphere\nManaCost:3\nTypes:Artifact\n"
               "S:Mode$ SetCost | ValidCard$ Card | Type$ Spell | Amount$ 3 | RaiseTo$ True | "
               "IsPresent$ Card.Self+untapped | PresentZone$ Battlefield\n"},
    // Only creature spells are floored; only the caster's spells (Activator$ You).
    {"selfsphere", "Name:Test Self Sphere\nManaCost:3\nTypes:Artifact\n"
                   "S:Mode$ SetCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 3 | RaiseTo$ True\n"},
    // Dream Chisel's shape: only a creature spell cast face down is cheaper.
    {"chisel", "Name:Test Chisel\nManaCost:2\nTypes:Artifact\n"
               "S:Mode$ ReduceCost | ValidCard$ Creature | ValidSpell$ Spell.isCastFaceDown | Activator$ You | "
               "Amount$ 1\n"},
    {"morphling", "Name:Test Morphling\nManaCost:4 U\nTypes:Creature Illusion\nPT:3/3\nK:Morph:2 U\n"},
    {"bearsphere", "Name:Test Bear Sphere\nManaCost:3\nTypes:Artifact\n"
                   "S:Mode$ SetCost | ValidCard$ Creature | Type$ Spell | Amount$ 3 | RaiseTo$ True\n"},
    // Liesa, Shroud of Dusk's two lines: the RaiseCost's PayLife<X> uses a card-defined X, not the payer's X.
    {"liesa", "Name:Test Liesa\nManaCost:2 W W B\nTypes:Legendary Creature Angel\nPT:5/5\n"
              "S:Mode$ ReduceCost | ValidCard$ Card.Self+wasCastFromCommand | Type$ Spell | Amount$ X | "
              "EffectZone$ Stack\n"
              "S:Mode$ RaiseCost | ValidCard$ Card.Self+wasCastFromCommand | Type$ Spell | Cost$ PayLife<X> | "
              "EffectZone$ Stack | Secondary$ True\n"
              "SVar:X:Count$CommanderCastFromCommandZone/Times.2\n"},
    // Tectonic Split's shape: Sac<X/Land> with X worked out from the lands you control.
    {"tectonic", "Name:Test Tectonic Split\nManaCost:4 G G\nTypes:Enchantment\n"
                 "S:Mode$ RaiseCost | ValidCard$ Card.Self | Activator$ You | Type$ Spell | "
                 "Cost$ Sac<X/Land/land(s)> | EffectZone$ All | Description$ x\n"
                 "SVar:X:Count$Valid Land.YouCtrl/HalfUp\n"},
};

std::string makeDeck(bool withBanner, const QString &commander = QStringLiteral("Test Leader"))
{
    DeckList deck;
    if (withBanner) {
        deck.setBannerCard(CardRef{commander});
        deck.addCard(commander, "main");
    }
    for (const char *name :
         {"Test Charm",       "Test Bear",        "Test Font",         "Test Unbound",      "Test Husk",
          "Test Dismissal",   "Test Rock",        "Test Oiled",        "Test Fast Forward", "Test Boon",
          "Test Tax",         "Test Sloth",       "Test Counter Font", "Test Rad Font",     "Test Dispute",
          "Test Opener",      "Test Veteran",     "Test Nocturne",     "Test Zenith",       "Test Sphere",
          "Test Self Sphere", "Test Bear Sphere", "Test Chisel",       "Test Morphling",    "Test Liesa",
          "Test Tectonic Split"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 10; ++i) {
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
    bool hasPayment = false;
    int x = -1;
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
    QList<int> sources;          ///< card ids to tap (ability 0)
    QList<QString> sourceChoice; ///< one choice per source, empty for none
};

class ReduceCostAmountTest : public ::testing::Test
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

    void startGame(bool commander = false,
                   bool automate = true,
                   const QString &commanderCard = QStringLiteral("Test Leader"))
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
            cmd.set_deck(makeDeck(commander, commanderCard));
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to, bool cast = false)
    {
        if (cast) {
            Command_MoveCard cmd;
            cmd.set_start_player_id(player->getPlayerId());
            cmd.set_start_zone(from);
            cmd.set_target_player_id(player->getPlayerId());
            cmd.set_target_zone(to);
            cmd.set_x(-1);
            cmd.set_y(0);
            cmd.set_intent(Command_MoveCard::INTENT_CAST);
            cmd.mutable_cards_to_move()->add_card()->set_card_id(card->getId());
            ResponseContainer rc(0);
            GameEventStorage ges;
            ASSERT_EQ(player->cmdMoveCard(cmd, rc, ges), Response::RespOk);
            return;
        }
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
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
        if (p.x >= 0) {
            cmd.set_x(p.x);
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

    /// Draws an arrow from the spell @p spell on the stack to @p target.
    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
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
};

/// The generic cost PayCost plans for @p spell, as text.
static std::string priced(Server_Player *player, const Server_Card *spell)
{
    GameEventStorage ges;
    ResponseContainer rc(0);
    Command_PayCost cmd;
    cmd.set_card_id(spell->getId());
    cmd.set_preview(true);
    EXPECT_EQ(player->cmdPayCost(cmd, rc, ges), Response::RespOk);
    auto *response = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
    return response ? response->cost() : std::string();
}

TEST(ReduceCostAmountParse, TalliesAndTheFormsThatStayManual)
{
    auto parse = [](const char *count) {
        return rules::CostModifier::parse(
            rules::ScriptAbility::parse("Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ X"),
            {{"X", count}});
    };
    EXPECT_EQ(parse("Count$CommanderCastFromCommandZone/Times.2").tallyTimes, 2);
    EXPECT_EQ(parse("Count$TotalCommanderCastFromCommandZone").tally, rules::CostModifier::Tally::TotalCommanderCasts);
    EXPECT_EQ(parse("Count$ValidGraveyard,Exile Creature.YouOwn").tally, rules::CostModifier::Tally::Zones);
    EXPECT_TRUE(parse("PlayerCountOpponents$CardsDrawn").isSupported());
    // Your own library is counted (#3434), an opponent's is hidden.
    EXPECT_EQ(parse("Count$ValidLibrary Dragon.YouOwn").tally, rules::CostModifier::Tally::Zones);
    EXPECT_FALSE(parse("Count$ValidLibrary Dragon.OppOwn").isSupported());
    EXPECT_FALSE(parse("Count$ValidBattlefield,Hand Artifact").isSupported());
    // #2296: the cost board fills who started the game, so the reduction is applied (StartingPlayerIsReadAtPricing).
    EXPECT_TRUE(parse("Count$StartingPlayer.0.1").isSupported());
}

TEST_F(ReduceCostAmountTest, StartingPlayerIsReadAtPricing)
{
    startGame();
    const int starting = game->getStartingPlayer();
    ASSERT_GE(starting, 0);
    Server_Player *first = players[0]->getPlayerId() == starting ? players[0] : players[1];
    Server_Player *second = first == players[0] ? players[1] : players[0];
    EXPECT_EQ(priced(first, put(first, "Test Opener", ZoneNames::STACK)), "2 R");
    EXPECT_EQ(priced(second, put(second, "Test Opener", ZoneNames::STACK)), "4 R");
}

TEST_F(ReduceCostAmountTest, YourTurnsIsReadAtPricing)
{
    startGame();
    Server_Player *p = players[0];
    const int taken = game->getTurnsTaken(p->getPlayerId());
    ASSERT_LE(taken, 4);
    EXPECT_EQ(priced(p, put(p, "Test Veteran", ZoneNames::STACK)),
              taken == 4 ? std::string("R") : std::to_string(4 - taken) + " R");
}

TEST_F(ReduceCostAmountTest, NightIsReadAtPricing)
{
    startGame();
    Server_Player *p = players[0];
    game->setDayTime(Server_Game::DayTime::Day);
    EXPECT_EQ(priced(p, put(p, "Test Nocturne", ZoneNames::STACK)), "4 R");
    game->setDayTime(Server_Game::DayTime::Night);
    EXPECT_EQ(priced(p, put(p, "Test Nocturne", ZoneNames::STACK)), "3 R");
}

TEST_F(ReduceCostAmountTest, OwnMainPhaseIsReadAtPricing)
{
    startGame();
    Server_Player *active = game->getActivePlayer() == players[0]->getPlayerId() ? players[0] : players[1];
    Server_Player *other = active == players[0] ? players[1] : players[0];
    for (const int phase : {3, 9}) { // both main phases
        game->setActivePhase(phase);
        EXPECT_EQ(priced(active, put(active, "Test Zenith", ZoneNames::STACK)), "2 R") << "phase " << phase;
    }
    game->setActivePhase(5); // declare attackers: not a main phase
    EXPECT_EQ(priced(active, put(active, "Test Zenith", ZoneNames::STACK)), "4 R");
    game->setActivePhase(3);
    EXPECT_EQ(priced(other, put(other, "Test Zenith", ZoneNames::STACK)), "4 R"); // not their turn
}

TEST_F(ReduceCostAmountTest, TotalCommanderCastsReadTheTaxCounters)
{
    startGame(true);
    Server_Player *p = players[0];
    put(p, "Test Font");
    ASSERT_EQ(p->getCommanders().size(), 1);
    Server_Counter *tax = p->getCounters().value(p->getCommanderTaxCounterId(p->getCommanders().first()));
    ASSERT_NE(tax, nullptr);
    tax->setCount(4); // cast twice
    EXPECT_EQ(priced(p, put(p, "Test Charm", ZoneNames::STACK)), "3 W");
}

TEST_F(ReduceCostAmountTest, ACommandersOwnEarlierCastsDoNotCountTheCurrentOne)
{
    startGame(true);
    Server_Player *p = players[0];
    put(p, "Test Unbound");
    auto *leader = const_cast<Server_Card *>(p->getCommanders().first());
    p->getCounters().value(p->getCommanderTaxCounterId(leader))->setCount(4);
    move(p, leader, ZoneNames::COMMAND, ZoneNames::STACK, /*cast=*/true);
    // {5}{W} less {2} for the two earlier casts, plus the {4} tax.
    EXPECT_EQ(priced(p, zone(p, ZoneNames::STACK)->getCards().first()), "3 W 4");
}

TEST_F(ReduceCostAmountTest, LiesaSelfDefinedXStaysManualAndIsNotThePayerX)
{
    startGame(true, true, QStringLiteral("Test Liesa"));
    game->setActivePhase(3);
    Server_Player *p = players[0];
    ASSERT_EQ(p->getCommanders().size(), 1);
    auto *liesa = const_cast<Server_Card *>(p->getCommanders().first());
    move(p, liesa, ZoneNames::COMMAND, ZoneNames::STACK);
    const int beforeLife = life(p);
    GameEventStorage ges;
    Paid paid = pay(p, liesa, ges, Pay{.x = 1});
    EXPECT_EQ(paid.code, Response::RespOk);
    EXPECT_EQ(paid.response.status(), Response_PayCost::UNSUPPORTED);
    EXPECT_FALSE(paid.response.paid());
    EXPECT_FALSE(paid.hasIssueContaining("the cost has X"));
    EXPECT_TRUE(paid.hasIssueContaining("pay by hand"));
    EXPECT_EQ(paid.response.life(), 0) << "Liesa's PayLife<X> is not turned into PayLife<1>";
    EXPECT_EQ(liesa->getXPaid(), -1) << "the card's own X is not the payer's announced X";
    EXPECT_EQ(life(p), beforeLife);
}

TEST_F(ReduceCostAmountTest, TectonicSplitLandCountXStaysManualAndIsNotThePayerX)
{
    startGame();
    game->setActivePhase(3);
    Server_Player *p = players[0];
    put(p, "Forest");
    put(p, "Forest");
    Server_Card *spell = put(p, "Test Tectonic Split", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int landsBefore = zone(p, ZoneNames::TABLE)->getCards().size();
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.x = 1});
    EXPECT_EQ(paid.code, Response::RespOk);
    EXPECT_EQ(paid.response.status(), Response_PayCost::UNSUPPORTED);
    EXPECT_FALSE(paid.response.paid());
    EXPECT_FALSE(paid.hasIssueContaining("the cost has X"));
    EXPECT_TRUE(paid.hasIssueContaining("pay by hand"));
    EXPECT_EQ(spell->getXPaid(), -1) << "the card's own X is not the payer's announced X";
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), landsBefore) << "no lands were sacrificed";
}

TEST_F(ReduceCostAmountTest, GraveyardAndExileAreCountedTogether)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Bear", ZoneNames::GRAVE);
    put(p, "Test Bear", ZoneNames::EXILE);
    put(p, "Test Rock", ZoneNames::EXILE);
    EXPECT_EQ(priced(p, put(p, "Test Husk", ZoneNames::STACK)), "4 B");
}

TEST_F(ReduceCostAmountTest, BattlefieldAndYourHandAreCountedTogether)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Rock");
    const Server_Card *spell = put(p, "Test Dismissal", ZoneNames::STACK);
    int artifacts = 1; // the one just put onto the battlefield, plus whatever was drawn
    for (const Server_Card *card : zone(p, ZoneNames::HAND)->getCards()) {
        artifacts += card->getName() == "Test Rock" ? 1 : 0;
    }
    const int generic = qMax(0, 4 - artifacts);
    EXPECT_EQ(priced(p, spell), generic == 0 ? std::string("U") : std::to_string(generic) + " U");
}

static Response::ResponseCode resolveCard(Server_Player *player, const Server_Card *card)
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

TEST_F(ReduceCostAmountTest, AnEffectsReduceCostPricesItsControllersSpellsUntilUndone)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *other = players[1];
    EXPECT_EQ(priced(p, put(p, "Test Bear", ZoneNames::STACK)), "1 G");
    ASSERT_EQ(resolveCard(p, put(p, "Test Boon", ZoneNames::STACK)), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(priced(p, put(p, "Test Bear", ZoneNames::STACK)), "G");
    // Only creature spells, and only its controller's.
    EXPECT_EQ(priced(p, put(p, "Test Charm", ZoneNames::STACK)), "5 W");
    EXPECT_EQ(priced(other, put(other, "Test Bear", ZoneNames::STACK)), "1 G");
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(priced(p, put(p, "Test Bear", ZoneNames::STACK)), "1 G");
}

TEST_F(ReduceCostAmountTest, AnEffectsRaiseCostTaxesOpponentsOnly)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *other = players[1];
    ASSERT_EQ(resolveCard(p, put(p, "Test Tax", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(priced(other, put(other, "Test Bear", ZoneNames::STACK)), "3 G");
    EXPECT_EQ(priced(p, put(p, "Test Bear", ZoneNames::STACK)), "1 G");
}

TEST_F(ReduceCostAmountTest, TheSourcesOwnPowerIsRead)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Oiled");
    EXPECT_EQ(priced(p, put(p, "Test Charm", ZoneNames::STACK)), "2 W");
}

TEST_F(ReduceCostAmountTest, OpponentsAttackedCountsDistinctAndSurvivesAttackerLeaving)
{
    startGame();
    Server_Player *p = players[0];
    EXPECT_EQ(priced(p, put(p, "Test Fast Forward", ZoneNames::STACK)), "3 R");

    Server_Card *bear1 = put(p, "Test Bear");
    Server_Card *bear2 = put(p, "Test Bear");
    ASSERT_TRUE(bear1 && bear2);
    game->setActivePhase(5); // DECLARE_ATTACKERS_PHASE
    for (Server_Card *attacker : {bear1, bear2}) {
        Command_DeclareAttacker decl;
        decl.set_card_id(attacker->getId());
        decl.set_defender_player_id(players[1]->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(p->cmdDeclareAttacker(decl, rc, ges), Response::RespOk);
    }
    {
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(p->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    }
    // Two attackers declared against the same opponent -> counts as 1 opponent attacked.
    EXPECT_EQ(priced(p, put(p, "Test Fast Forward", ZoneNames::STACK)), "2 R");

    // Moving an attacker to the graveyard later in the turn must not veto or erase the reduction.
    move(p, bear1, ZoneNames::TABLE, ZoneNames::GRAVE);
    EXPECT_EQ(priced(p, put(p, "Test Fast Forward", ZoneNames::STACK)), "2 R");
}

TEST_F(ReduceCostAmountTest, CountersAmongPlayersAndPermanentsSkipBookkeepingCounters)
{
    startGame(true); // commander game: tax, poison and mana pool counters sit on every player
    Server_Player *p = players[0];
    ASSERT_EQ(p->getCommanders().size(), 1);
    Server_Counter *tax = p->getCounters().value(p->getCommanderTaxCounterId(p->getCommanders().first()));
    ASSERT_NE(tax, nullptr);
    ASSERT_TRUE(tax->setCount(4) || tax->getCount() == 4); // a tally, not a counter among players
    Server_Card *rock = put(p, "Test Rock");
    ASSERT_NE(rock, nullptr);
    ASSERT_TRUE(rock->setCounterByType(QStringLiteral("CHARGE"), 1));
    EXPECT_EQ(priced(p, put(p, "Test Sloth", ZoneNames::STACK)), "9 G G");

    Server_Counter *poison = nullptr;
    for (Server_Counter *counter : p->getCounters()) {
        if (counter->getName() == QLatin1String("poison")) {
            poison = counter;
        }
    }
    ASSERT_NE(poison, nullptr);
    ASSERT_TRUE(poison->setCount(1) || poison->getCount() == 1); // a real player counter
    EXPECT_EQ(priced(p, zone(p, ZoneNames::STACK)->getCards().first()), "8 G G");
}

TEST_F(ReduceCostAmountTest, AbilityOwnReduceCostReadsAPlayerCounter)
{
    startGame(true);
    Server_Player *p = players[0];
    Server_Card *font = put(p, "Test Counter Font");
    ASSERT_NE(font, nullptr);
    Server_Counter *poison = nullptr;
    for (Server_Counter *counter : p->getCounters()) {
        if (counter->getName() == QLatin1String("poison")) {
            poison = counter;
        }
    }
    ASSERT_NE(poison, nullptr);
    ASSERT_TRUE(poison->setCount(2) || poison->getCount() == 2);
    Command_ActivateAbility act;
    act.set_card_id(font->getId());
    act.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdActivateAbility(act, rc, ges), Response::RespOk);
    const QList<Server_Card *> stack = zone(p, ZoneNames::STACK)->getCards();
    ASSERT_FALSE(stack.isEmpty());
    const Paid planned = pay(p, stack.last(), ges, Pay{.preview = true});
    ASSERT_EQ(planned.code, Response::RespOk);
    EXPECT_EQ(planned.response.base_cost(), "5");
    EXPECT_EQ(planned.response.cost(), "3");
}

TEST_F(ReduceCostAmountTest, AbilityOwnReduceCostReadsRadCountersUnderTheServersName)
{
    startGame(true);
    Server_Player *p = players[0];
    Command_CreateCounter create;
    create.set_counter_name("Radiation"); // as the server names the counter it puts on a player
    create.set_value(2);
    ResponseContainer rc(0);
    GameEventStorage made;
    ASSERT_EQ(p->cmdCreateCounter(create, rc, made), Response::RespOk);
    Server_Card *font = put(p, "Test Rad Font");
    ASSERT_NE(font, nullptr);
    Command_ActivateAbility act;
    act.set_card_id(font->getId());
    act.set_ability_index(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdActivateAbility(act, rc, ges), Response::RespOk);
    const QList<Server_Card *> stack = zone(p, ZoneNames::STACK)->getCards();
    ASSERT_FALSE(stack.isEmpty());
    const Paid planned = pay(p, stack.last(), ges, Pay{.preview = true});
    ASSERT_EQ(planned.code, Response::RespOk);
    EXPECT_EQ(planned.response.base_cost(), "5");
    EXPECT_EQ(planned.response.cost(), "3");

    // It is one of the counters among players and permanents too.
    EXPECT_EQ(priced(p, put(p, "Test Sloth", ZoneNames::STACK)), "8 G G");
}

TEST_F(ReduceCostAmountTest, SpellTargetFilterMatchesOnlySpellsOnTheStack)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *permanent = put(p, "Test Bear");
    ASSERT_NE(permanent, nullptr);
    Server_Card *toPermanent = put(p, "Test Dispute", ZoneNames::STACK);
    ASSERT_NE(toPermanent, nullptr);
    ASSERT_EQ(arrow(p, toPermanent, permanent), Response::RespOk);
    EXPECT_EQ(priced(p, toPermanent), "4 U"); // a creature permanent is not a creature spell

    Server_Card *bearSpell = put(p, "Test Bear", ZoneNames::STACK);
    Server_Card *toSpell = put(p, "Test Dispute", ZoneNames::STACK);
    ASSERT_TRUE(bearSpell && toSpell);
    ASSERT_EQ(arrow(p, toSpell, bearSpell), Response::RespOk);
    EXPECT_EQ(priced(p, toSpell), "2 U");
}

TEST_F(ReduceCostAmountTest, TrinisphereRaisesMinimumTotalCost)
{
    startGame();
    Server_Player *p = players[0];

    // Put Test Sphere (Trinisphere) onto the battlefield untapped
    Server_Card *sphere = put(p, "Test Sphere");
    ASSERT_NE(sphere, nullptr);
    EXPECT_FALSE(sphere->getTapped());

    // A 1-mana spell should be raised to 3 by the untapped Trinisphere
    Server_Card *oneDrop = put(p, "Test Rock", ZoneNames::STACK);
    ASSERT_NE(oneDrop, nullptr);
    EXPECT_EQ(priced(p, oneDrop), "3");

    // Tap the sphere and verify the spell stays at its original cost
    sphere->setTapped(true);
    EXPECT_TRUE(sphere->getTapped());
    EXPECT_EQ(priced(p, oneDrop), "1");
}

TEST_F(ReduceCostAmountTest, SetCostValidCardIsMatchedAgainstTheSpellNotTheSource)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Self Sphere");
    Server_Card *rock = put(p, "Test Rock", ZoneNames::STACK);
    ASSERT_NE(rock, nullptr);
    EXPECT_EQ(priced(p, rock), "1"); // Card.Self covers only the sphere itself, not other spells
}

TEST_F(ReduceCostAmountTest, SetCostSpellTypeFilterReadsTheCastSpell)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Bear Sphere"); // an artifact: the Creature filter reads the cast spell, not this
    Server_Card *bear = put(p, "Test Bear", ZoneNames::STACK);
    Server_Card *rock = put(p, "Test Rock", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(rock, nullptr);
    EXPECT_EQ(priced(p, bear), "2 G");
    EXPECT_EQ(priced(p, rock), "1");
}
TEST(ReduceCostAmountParse, RelativeBoardCountsAndManaPlusAmountReductions)
{
    auto staticMod = [](const char *line, const QMap<QString, QString> &svars = {}) {
        return rules::CostModifier::parse(rules::ScriptAbility::parse(QString::fromLatin1(line)), svars);
    };
    // `Relative$ True` with a board count is read from the caster's side of the table.
    const auto radix = staticMod(
        "Mode$ ReduceCost | ValidCard$ Artifact | Activator$ Player | Type$ Spell | Amount$ X | Relative$ True",
        {{"X", "Count$Valid Artifact.YouCtrl"}});
    EXPECT_TRUE(radix.isSupported()) << radix.reasons.join(",").toStdString();
    EXPECT_TRUE(radix.relative);
    // Counts of what was paid or targeted while casting still need the payment.
    EXPECT_FALSE(staticMod("Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ X | Relative$ True",
                           {{"X", "Count$xPaid"}})
                     .isSupported());
    // An ability's `ReduceCost$ <mana> | ReduceAmount$ <count>`: the whole mana cost, while the count holds.
    const rules::CostModifier drone = rules::CostModifier::fromAbilityParam(
        rules::ScriptAbility::parse(QStringLiteral("AB$ Draw | Cost$ 1 U T | ReduceCost$ 1 U | ReduceAmount$ X")),
        {{"X", "Count$Compare Y GE1.1.0"}, {"Y", "Count$Valid Artifact.YouCtrl"}});
    EXPECT_TRUE(drone.isSupported()) << drone.reasons.join(",").toStdString();
    EXPECT_TRUE(drone.counted);
    EXPECT_FALSE(drone.colors.isEmpty());
}

TEST_F(ReduceCostAmountTest, FaceDownCastReductionAppliesToTheFlatThree)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *morph = put(p, "Test Morphling", ZoneNames::STACK);
    ASSERT_NE(morph, nullptr);
    morph->setFaceDown(true);
    EXPECT_EQ(priced(p, morph), "3"); // no Chisel: the flat {3}
    put(p, "Test Chisel");
    EXPECT_EQ(priced(p, morph), "2");
    put(p, "Test Chisel");
    EXPECT_EQ(priced(p, morph), "1");
}

TEST_F(ReduceCostAmountTest, FaceDownReductionNeverGoesBelowZeroAndIgnoresNormalCasts)
{
    startGame();
    Server_Player *p = players[0];
    for (int i = 0; i < 4; ++i) {
        put(p, "Test Chisel");
    }
    Server_Card *morph = put(p, "Test Morphling", ZoneNames::STACK);
    ASSERT_NE(morph, nullptr);
    EXPECT_EQ(priced(p, morph), "4 U"); // cast face up: unaffected
    morph->setFaceDown(true);
    EXPECT_EQ(priced(p, morph), "0");
}

TEST_F(ReduceCostAmountTest, AnOpponentsChiselDoesNothingToAFaceDownCast)
{
    startGame();
    put(players[1], "Test Chisel");
    Server_Card *morph = put(players[0], "Test Morphling", ZoneNames::STACK);
    ASSERT_NE(morph, nullptr);
    morph->setFaceDown(true);
    EXPECT_EQ(priced(players[0], morph), "3");
}

TEST(ReduceCostAmountParse, IsCastFaceDownIsReadAsASpellGate)
{
    const rules::CostModifier mod = rules::CostModifier::parse(
        rules::ScriptAbility::parse(QStringLiteral("Mode$ ReduceCost | ValidCard$ Creature | ValidSpell$ "
                                                   "Spell.isCastFaceDown | Activator$ You | Amount$ 1")),
        {});
    EXPECT_TRUE(mod.isSupported()) << mod.reasons.join(",").toStdString();
    EXPECT_TRUE(rules::SpellAbilitySelector::parse(QStringLiteral("Spell.isCastFaceDown"), true).isSupported());
}

// isCastFaceDown is only read where the price is computed; the shared selector refuses it for every other consumer.
TEST(ReduceCostAmountParse, IsCastFaceDownIsRefusedOutsidePricing)
{
    EXPECT_FALSE(rules::SpellAbilitySelector::parse(QStringLiteral("Spell.isCastFaceDown")).isSupported());
    EXPECT_FALSE(rules::SpellAbilitySelector::parse(QStringLiteral("Spell.Creature+isCastFaceDown")).isSupported());
    // An unrelated cast mode is unchanged.
    EXPECT_TRUE(rules::SpellAbilitySelector::parse(QStringLiteral("Spell.Flashback")).isSupported());

    const rules::CastRestrictionStatic flash = rules::CastRestrictionStatic::parse(rules::ScriptAbility::parse(
        QStringLiteral("Mode$ CastWithFlash | ValidCard$ Creature | ValidSA$ Spell.isCastFaceDown | Caster$ You")));
    EXPECT_FALSE(flash.isSupported());
    EXPECT_TRUE(flash.reasons.contains(QStringLiteral("valid_sa:Spell.isCastFaceDown")))
        << flash.reasons.join(",").toStdString();
    // A negated term is refused under the word as written.
    const rules::SpellAbilitySelector negated =
        rules::SpellAbilitySelector::parse(QStringLiteral("Spell.!isCastFaceDown"));
    EXPECT_FALSE(negated.isSupported());
    EXPECT_TRUE(negated.unsupported.contains(QStringLiteral("!isCastFaceDown")))
        << negated.unsupported.join(",").toStdString();

    const rules::AlternativeCostStatic alt = rules::AlternativeCostStatic::parse(
        rules::ScriptAbility::parse(
            QStringLiteral("Mode$ AlternativeCost | ValidSA$ Spell.isCastFaceDown | EffectZone$ All | Cost$ 1")),
        {});
    EXPECT_TRUE(alt.reasons.contains(QStringLiteral("validSA:Spell.isCastFaceDown")))
        << alt.reasons.join(",").toStdString();
}

} // namespace
