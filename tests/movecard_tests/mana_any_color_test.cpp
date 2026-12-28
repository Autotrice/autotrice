/** @file mana_any_color_test.cpp
 *  @brief MANA-CONVERT: "spend mana as though it were mana of any color/type", from `ManaConvert` statics and from the
 *  permission a card was cast with (`MayPlayIgnoreColor$`, `MayPlayIgnoreType$`). Made-up cards with real lines.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_play_permissions.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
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
    // Mycosynth Lattice, Chromatic Orrery, Sunglasses of Urza, Vizier of the Menagerie, Agatha's Soul Cauldron,
    // Manascape Refractor, Celestial Dawn, Nathan Drake.
    {"lattice", "Name:Test Lattice\nManaCost:6\nTypes:Artifact\nS:Mode$ ManaConvert | ManaConversion$ "
                "AnyType->AnyColor\n"},
    {"orrery", "Name:Test Orrery\nManaCost:7\nTypes:Artifact\nS:Mode$ ManaConvert | ValidPlayer$ You | "
               "ManaConversion$ AnyType->AnyColor\n"},
    {"glasses", "Name:Test Glasses\nManaCost:3\nTypes:Artifact\nS:Mode$ ManaConvert | ValidPlayer$ You | "
                "ManaConversion$ White->Red\n"},
    {"vizier", "Name:Test Vizier\nManaCost:3 G\nTypes:Creature Cleric\nPT:3/4\nS:Mode$ ManaConvert | ValidPlayer$ You "
               "| ValidCard$ Creature.YouCtrl | ValidSA$ Spell | ManaConversion$ AnyType->AnyType\n"},
    {"cauldron", "Name:Test Cauldron\nManaCost:2\nTypes:Artifact\nS:Mode$ ManaConvert | ValidPlayer$ You | ValidCard$ "
                 "Creature.YouCtrl+inZoneBattlefield | ValidSA$ Activated | ManaConversion$ AnyType->AnyColor\n"},
    {"refractor",
     "Name:Test Refractor\nManaCost:3\nTypes:Artifact\nS:Mode$ ManaConvert | ValidPlayer$ You | ValidCard$ "
     "Card.Self | ValidSA$ Activated | ManaConversion$ AnyType->AnyColor\n"
     "A:AB$ Mana | Cost$ G T | Produced$ R\n"},
    {"plainfilter", "Name:Test Plain Filter\nManaCost:3\nTypes:Artifact\nA:AB$ Mana | Cost$ G T | Produced$ R\n"},
    {"dawn", "Name:Test Dawn\nManaCost:1 W W\nTypes:Enchantment\nS:Mode$ ManaConvert | ValidPlayer$ You | "
             "ManaConversion$ White->AnyColor nonWhite<-C\n"},
    {"drake", "Name:Test Drake\nManaCost:1 R\nTypes:Creature Human\nPT:2/2\nS:Mode$ ManaConvert | ValidPlayer$ You | "
              "ValidCard$ Card.YouDontOwn+YouCtrl | ValidSA$ Spell | ManaConversion$ AnyType->AnyColor\n"},
    {"raider", "Name:Test Raider Crypt\nManaCost:1\nTypes:Artifact\nS:Mode$ Continuous | Affected$ Card.nonLand | "
               "AffectedZone$ Exile | MayPlay$ True | MayPlayIgnoreType$ True\n"},
    {"ziggurat", "Name:Test Ziggurat\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ "
                 "Spell.Creature\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"giant", "Name:Test Giant\nManaCost:R R\nTypes:Creature Giant\nPT:4/4\n"},
    {"pumper", "Name:Test Pumper\nManaCost:1\nTypes:Creature Elf\nPT:1/1\nA:AB$ Draw | Cost$ R | NumCards$ 1\n"},
    {"engine", "Name:Test Engine\nManaCost:1\nTypes:Artifact\nA:AB$ Draw | Cost$ R | NumCards$ 1\n"},
    {"seer", "Name:Test Seer\nManaCost:C R\nTypes:Creature Eldrazi\nPT:2/2\n"},
    {"convoker", "Name:Test Convoker\nManaCost:W R\nTypes:Sorcery\nK:Convoke\nA:SP$ Draw | NumCards$ 1\n"},
    // Hostage Taker's and Stolen Strategy's grant, on a spell that takes the top of the caster's library.
    {"stealtype", "Name:Test Steal Type\nManaCost:1\nTypes:Sorcery\nA:SP$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ "
                  "All | DestinationZone$ Exile | RememberChanged$ True | SubAbility$ DBEffect\n"
                  "SVar:DBEffect:DB$ Effect | StaticAbilities$ STPlay | RememberObjects$ Remembered | Duration$ "
                  "Permanent | ForgetOnMoved$ Exile\n"
                  "SVar:STPlay:Mode$ Continuous | MayPlay$ True | MayPlayIgnoreType$ True | Affected$ "
                  "Card.IsRemembered+nonLand | AffectedZone$ Exile\n"},
    // Static permissions on a permanent: any color, any type, and none of it.
    {"crypt", "Name:Test Crypt\nManaCost:1\nTypes:Artifact\nS:Mode$ Continuous | Affected$ Card.YouOwn+nonLand | "
              "AffectedZone$ Graveyard | MayPlay$ True | MayPlayIgnoreColor$ True\n"},
    {"typecrypt", "Name:Test Type Crypt\nManaCost:1\nTypes:Artifact\nS:Mode$ Continuous | Affected$ "
                  "Card.YouOwn+nonLand | AffectedZone$ Graveyard | MayPlay$ True | MayPlayIgnoreType$ True\n"},
    {"plaincrypt", "Name:Test Plain Crypt\nManaCost:1\nTypes:Artifact\nS:Mode$ Continuous | Affected$ "
                   "Card.YouOwn+nonLand | AffectedZone$ Graveyard | MayPlay$ True\n"},
};

std::string makeDeck(bool withBanner)
{
    DeckList deck;
    if (withBanner) {
        deck.setBannerCard(CardRef{"Test Leader"});
    }
    for (const char *name :
         {"Test Lattice",    "Test Orrery",       "Test Glasses",    "Test Vizier",      "Test Cauldron",
          "Test Refractor",  "Test Plain Filter", "Test Dawn",       "Test Drake",       "Test Bolt",
          "Test Giant",      "Test Pumper",       "Test Engine",     "Test Seer",        "Test Convoker",
          "Test Steal Type", "Test Crypt",        "Test Type Crypt", "Test Plain Crypt", "Test Raider Crypt",
          "Test Ziggurat"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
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
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
    QList<int> sources;          ///< card ids to tap (ability 0)
    QList<QString> sourceChoice; ///< one choice per source, empty for none
};

class ManaAnyColorTest : public ::testing::Test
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
            cmd.set_deck(makeDeck(commander));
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

    /// Reads the permissions of @p player as the server does after every command, then casts @p card from @p from.
    void cast(Server_Player *player, Server_Card *card, const char *from)
    {
        serverrules::playPermissionsOf(game, server.library, player->getPlayerId());
        move(player, card, from, ZoneNames::STACK);
        serverrules::playPermissionsOf(game, server.library, player->getPlayerId());
    }

    /// The {R} Draw ability of @p card, on the stack and unpaid.
    static Server_Card *activate(Server_Player *player, const Server_Card *card)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        const QList<Server_Card *> stack = zone(player, ZoneNames::STACK)->getCards();
        return stack.isEmpty() ? nullptr : stack.last();
    }

    static Response::ResponseCode tap(Server_Player *player, const Server_Card *card)
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdTapForMana(cmd, rc, ges);
    }

    /// Asks the server to pay for @p spell on its own: true when it did.
    static bool paysAlone(Server_Player *player, const Server_Card *spell)
    {
        GameEventStorage ges;
        return pay(player, spell, ges).response.paid();
    }
};

TEST_F(ManaAnyColorTest, OrreryPaysAColorWithAnotherAndUndoRestoresThePool)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bolt = put(p, "Test Bolt", ZoneNames::STACK);
    setPool(p, "g", 1);
    EXPECT_FALSE(paysAlone(p, bolt)) << "green is not red without the Orrery";
    EXPECT_EQ(pool(p, "g"), 1);

    put(p, "Test Orrery");
    EXPECT_TRUE(paysAlone(p, bolt));
    EXPECT_EQ(pool(p, "g"), 0);
    EXPECT_EQ(bolt->getManaSpent(), QList<int>({0, 0, 0, 0, 1, 0})) << "the color spent is the mana's own";
    GameEventStorage undo;
    ASSERT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_EQ(pool(p, "g"), 1);
}

TEST_F(ManaAnyColorTest, AChosenPaymentIsCheckedTheSameWay)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bolt = put(p, "Test Bolt", ZoneNames::STACK);
    setPool(p, "g", 1);
    setPool(p, "u", 1);
    GameEventStorage ges;
    EXPECT_TRUE(pay(p, bolt, ges, Pay{.preview = true, .hasPayment = true, .g = 1}).hasIssueContaining("wrong colour"));

    put(p, "Test Orrery");
    EXPECT_FALSE(paysAlone(p, bolt)) << "blue or green: the player picks";
    const Paid chosen = pay(p, bolt, ges, Pay{.hasPayment = true, .g = 1});
    EXPECT_TRUE(chosen.response.paid());
    EXPECT_EQ(chosen.response.issues_size(), 0);
    EXPECT_EQ(pool(p, "u"), 1);
}

TEST_F(ManaAnyColorTest, AnyColorDoesNotPayColorlessButAnyTypeDoes)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *seer = put(p, "Test Seer", ZoneNames::STACK);
    put(p, "Test Orrery");
    setPool(p, "g", 2);
    GameEventStorage ges;
    const Paid refused = pay(p, seer, ges);
    EXPECT_FALSE(refused.response.paid());
    EXPECT_EQ(refused.response.status(), Response_PayCost::INSUFFICIENT);
    EXPECT_EQ(pool(p, "g"), 2);

    put(p, "Test Vizier");
    EXPECT_TRUE(paysAlone(p, seer));
    EXPECT_EQ(pool(p, "g"), 0);
}

TEST_F(ManaAnyColorTest, OnlyTheNamedSpellsGetIt)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Vizier");
    Server_Card *bolt = put(p, "Test Bolt", ZoneNames::STACK);
    setPool(p, "g", 2);
    EXPECT_FALSE(paysAlone(p, bolt)) << "an instant is no creature spell";
    EXPECT_EQ(pool(p, "g"), 2);
    move(p, bolt, ZoneNames::STACK, ZoneNames::GRAVE); // a creature is cast with the stack empty
    Server_Card *giant = put(p, "Test Giant", ZoneNames::STACK);
    EXPECT_TRUE(paysAlone(p, giant));

    Server_Card *token = activate(p, put(p, "Test Pumper"));
    ASSERT_NE(token, nullptr);
    setPool(p, "g", 1);
    EXPECT_FALSE(paysAlone(p, token)) << "ValidSA$ Spell: not a creature's ability";
}

TEST_F(ManaAnyColorTest, OnlyOneConversionNamedByTheLine)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Glasses");
    Server_Card *bolt = put(p, "Test Bolt", ZoneNames::STACK);
    setPool(p, "g", 1);
    EXPECT_FALSE(paysAlone(p, bolt));
    setPool(p, "g", 0);
    setPool(p, "w", 1);
    EXPECT_TRUE(paysAlone(p, bolt));
}

TEST_F(ManaAnyColorTest, AnOpponentDoesNotBenefitUnlessTheLineSaysPlayers)
{
    startGame();
    put(players[0], "Test Orrery");
    Server_Card *bolt = put(players[1], "Test Bolt", ZoneNames::STACK);
    setPool(players[1], "g", 1);
    EXPECT_FALSE(paysAlone(players[1], bolt));
    put(players[0], "Test Lattice");
    EXPECT_TRUE(paysAlone(players[1], bolt));
}

TEST_F(ManaAnyColorTest, StopsWhenTheSourceLeaves)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *orrery = put(p, "Test Orrery");
    Server_Card *bolt = put(p, "Test Bolt", ZoneNames::STACK);
    setPool(p, "g", 1);
    GameEventStorage ges;
    EXPECT_EQ(pay(p, bolt, ges, Pay{.preview = true}).response.status(), Response_PayCost::FORCED);
    move(p, orrery, ZoneNames::TABLE, ZoneNames::GRAVE);
    EXPECT_FALSE(paysAlone(p, bolt));
    EXPECT_EQ(pool(p, "g"), 1);
}

TEST_F(ManaAnyColorTest, AbilitiesOfCreaturesOnly)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Cauldron");
    Server_Card *bolt = put(p, "Test Bolt", ZoneNames::STACK);
    setPool(p, "g", 1);
    EXPECT_FALSE(paysAlone(p, bolt)) << "ValidSA$ Activated: not a spell";
    Server_Card *ofArtifact = activate(p, put(p, "Test Engine"));
    ASSERT_NE(ofArtifact, nullptr);
    EXPECT_FALSE(paysAlone(p, ofArtifact));
    Server_Card *ofCreature = activate(p, put(p, "Test Pumper"));
    ASSERT_NE(ofCreature, nullptr);
    EXPECT_TRUE(paysAlone(p, ofCreature));
}

TEST_F(ManaAnyColorTest, AManaAbilitysOwnCostFollowsCardSelf)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *refractor = put(p, "Test Refractor");
    Server_Card *other = put(p, "Test Plain Filter");
    setPool(p, "u", 1);
    EXPECT_NE(tap(p, other), Response::RespOk) << "Card.Self: not another permanent's ability";
    EXPECT_EQ(pool(p, "u"), 1);
    EXPECT_FALSE(other->getTapped());
    ASSERT_EQ(tap(p, refractor), Response::RespOk);
    EXPECT_EQ(pool(p, "u"), 0);
    EXPECT_EQ(pool(p, "r"), 1);
    GameEventStorage undo;
    ASSERT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_EQ(pool(p, "u"), 1);
    EXPECT_EQ(pool(p, "r"), 0);
    EXPECT_FALSE(refractor->getTapped());
}

TEST_F(ManaAnyColorTest, LandsStillTapForManaAndPayInOneStep)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Orrery");
    Server_Card *forest = put(p, "Forest");
    Server_Card *bolt = put(p, "Test Bolt", ZoneNames::STACK);
    GameEventStorage ges;
    Pay request;
    request.sources = {forest->getId()};
    EXPECT_TRUE(pay(p, bolt, ges, request).response.paid());
    EXPECT_TRUE(forest->getTapped());
    EXPECT_EQ(pool(p, "g"), 0);
    GameEventStorage undo;
    ASSERT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_FALSE(forest->getTapped());
    EXPECT_EQ(pool(p, "g"), 0);
}

TEST_F(ManaAnyColorTest, ALineThatAlsoTakesWaysAwayIsLeftToThePlayer)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Dawn");
    Server_Card *bolt = put(p, "Test Bolt", ZoneNames::STACK);
    setPool(p, "r", 1);
    GameEventStorage ges;
    const Paid asked = pay(p, bolt, ges);
    EXPECT_FALSE(asked.response.paid()) << "red is only colorless under it";
    EXPECT_TRUE(asked.hasIssueContaining("short"));
    EXPECT_EQ(pool(p, "r"), 1);
    EXPECT_NE(tap(p, put(p, "Forest")), Response::RespOk) << "a line that takes ways away leaves taps to the player";
}

TEST_F(ManaAnyColorTest, AnUnreadSelectorGivesNothingAndSaysSo)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Drake");
    Server_Card *bolt = put(p, "Test Bolt", ZoneNames::STACK);
    setPool(p, "g", 1);
    GameEventStorage ges;
    const Paid asked = pay(p, bolt, ges);
    EXPECT_FALSE(asked.response.paid());
    EXPECT_TRUE(asked.hasIssueContaining("Test Drake"));
    EXPECT_EQ(tap(p, put(p, "Forest")), Response::RespOk) << "it changes nothing about making mana";
}

TEST_F(ManaAnyColorTest, AnUnreadSpellOnlyLineSaysNothingOfAnAbilitysPayment)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Drake");
    Server_Card *token = activate(p, put(p, "Test Engine"));
    ASSERT_NE(token, nullptr);
    setPool(p, "r", 1);
    GameEventStorage ges;
    const Paid ability = pay(p, token, ges);
    EXPECT_FALSE(ability.hasIssueContaining("Test Drake")) << "ValidSA$ Spell never reaches an ability";
    Server_Card *bolt = put(p, "Test Bolt", ZoneNames::STACK);
    GameEventStorage spellGes;
    EXPECT_TRUE(pay(p, bolt, spellGes).hasIssueContaining("Test Drake")) << "a spell payment still has it";
}

TEST_F(ManaAnyColorTest, AConvokedCreatureIsNotManaOfAnyColor)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Orrery");
    Server_Card *green = put(p, "Test Vizier"); // a green creature: it can't pay {W} or {R}
    Server_Card *spell = put(p, "Test Convoker", ZoneNames::STACK);
    setPool(p, "u", 1);
    Command_PayCost cmd;
    cmd.set_card_id(spell->getId());
    auto *convoke = cmd.add_sources();
    convoke->set_card_id(green->getId());
    convoke->set_ability_index(CostPayRequest::kConvokeAbilityIndex);
    ResponseContainer rc(0);
    GameEventStorage ges;
    p->cmdPayCost(cmd, rc, ges);
    EXPECT_EQ(pool(p, "u"), 1);
    EXPECT_FALSE(green->getTapped());
}

TEST_F(ManaAnyColorTest, CastWithAnAnyColorPermission)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *crypt = put(p, "Test Crypt");
    Server_Card *giant = put(p, "Test Giant", ZoneNames::GRAVE);
    Server_Card *bolt = put(p, "Test Bolt", ZoneNames::STACK);
    setPool(p, "g", 2);
    EXPECT_FALSE(paysAlone(p, bolt)) << "cast from the hand, not with the permission";
    move(p, bolt, ZoneNames::STACK, ZoneNames::EXILE); // a creature is cast with the stack empty
    cast(p, giant, ZoneNames::GRAVE);
    move(p, crypt, ZoneNames::TABLE, ZoneNames::GRAVE); // the spell was cast with it already
    EXPECT_TRUE(paysAlone(p, giant));
    EXPECT_EQ(pool(p, "g"), 0);
    EXPECT_EQ(giant->getManaSpent(), QList<int>({0, 0, 0, 0, 2, 0}));
    GameEventStorage undo;
    ASSERT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_EQ(pool(p, "g"), 2);
}

TEST_F(ManaAnyColorTest, AnOpponentsExiledCardCastWithThePermission)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Raider Crypt");
    Server_Card *theirs = put(players[1], "Test Bolt", ZoneNames::EXILE);
    setPool(p, "g", 1);
    serverrules::playPermissionsOf(game, server.library, p->getPlayerId());
    CardToMove cardToMove;
    cardToMove.set_card_id(theirs->getId());
    GameEventStorage ges;
    // Moved the way a server effect does it; cast_others_cards_test casts one through Command_MoveCard.
    const Server_AbstractPlayer::CrossOwnerMoves cross(p);
    ASSERT_EQ(p->moveCard(ges, zone(players[1], ZoneNames::EXILE), {&cardToMove}, zone(p, ZoneNames::STACK), 0, 0),
              Response::RespOk);
    Server_Card *spell = zone(p, ZoneNames::STACK)->getCards().first();
    EXPECT_TRUE(paysAlone(p, spell));
    EXPECT_EQ(pool(p, "g"), 0);
}

TEST_F(ManaAnyColorTest, ARestrictionOnTheManaStillApplies)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Orrery");
    Server_Card *bolt = put(p, "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(tap(p, put(p, "Test Ziggurat")), Response::RespOk);
    ASSERT_EQ(pool(p, "g"), 1);
    EXPECT_FALSE(paysAlone(p, bolt)) << "creature spells only, whatever color it counts as";
    EXPECT_EQ(pool(p, "g"), 1);
    setPool(p, "u", 1);
    EXPECT_TRUE(paysAlone(p, bolt));
    EXPECT_EQ(pool(p, "g"), 1);
    EXPECT_EQ(pool(p, "u"), 0);
}

TEST_F(ManaAnyColorTest, APlainPermissionGivesNothing)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Plain Crypt");
    Server_Card *giant = put(p, "Test Giant", ZoneNames::GRAVE);
    setPool(p, "g", 2);
    cast(p, giant, ZoneNames::GRAVE);
    EXPECT_FALSE(paysAlone(p, giant));
    EXPECT_EQ(pool(p, "g"), 2);
}

TEST_F(ManaAnyColorTest, ThePermissionEndsWithItsSource)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *crypt = put(p, "Test Crypt");
    Server_Card *giant = put(p, "Test Giant", ZoneNames::GRAVE);
    serverrules::playPermissionsOf(game, server.library, p->getPlayerId());
    move(p, crypt, ZoneNames::TABLE, ZoneNames::GRAVE);
    setPool(p, "g", 2);
    cast(p, giant, ZoneNames::GRAVE);
    EXPECT_FALSE(paysAlone(p, giant));
}

TEST_F(ManaAnyColorTest, ColorlessPipsNeedTheAnyTypePermission)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *crypt = put(p, "Test Crypt");
    Server_Card *seer = put(p, "Test Seer", ZoneNames::GRAVE);
    setPool(p, "g", 2);
    cast(p, seer, ZoneNames::GRAVE);
    EXPECT_FALSE(paysAlone(p, seer));

    move(p, seer, ZoneNames::STACK, ZoneNames::GRAVE);
    move(p, crypt, ZoneNames::TABLE, ZoneNames::EXILE);
    put(p, "Test Type Crypt");
    cast(p, seer, ZoneNames::GRAVE);
    EXPECT_TRUE(paysAlone(p, seer));
    EXPECT_EQ(pool(p, "g"), 0);
}

TEST_F(ManaAnyColorTest, AnEffectsPermissionOnAnExiledCard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *steal = put(p, "Test Steal Type", ZoneNames::STACK);
    Server_Card *seer = put(p, "Test Seer", ZoneNames::HAND);
    CardToMove top;
    top.set_card_id(seer->getId());
    GameEventStorage ges;
    ASSERT_EQ(p->moveCard(ges, zone(p, ZoneNames::HAND), {&top}, zone(p, ZoneNames::DECK), 0, 0), Response::RespOk);
    Command_ResolveCard resolve;
    resolve.set_card_id(steal->getId());
    ResponseContainer rc(0);
    ASSERT_EQ(p->cmdResolveCard(resolve, rc, ges), Response::RespOk);
    ASSERT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 1);
    Server_Card *exiled = zone(p, ZoneNames::EXILE)->getCards().first();
    ASSERT_EQ(exiled->getName(), QStringLiteral("Test Seer"));
    setPool(p, "g", 2);
    cast(p, exiled, ZoneNames::EXILE);
    EXPECT_TRUE(paysAlone(p, exiled));
    EXPECT_EQ(pool(p, "g"), 0);
}

} // namespace

int main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
