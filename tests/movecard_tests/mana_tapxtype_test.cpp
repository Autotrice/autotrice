/** @file mana_tapxtype_test.cpp
 *  @brief MANA-TAPX: mana abilities whose cost taps one other untapped permanent the player picks (`tapXType<1/Valid>`,
 *         with or without `T`). The pick is asked for and sent in the sacrifice fields, and is only ever tapped.
 *         Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "game/server_rules_capabilities.h"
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_create_token.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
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
    {"bear", "Name:Test Bear\nManaCost:G\nTypes:Creature Bear\nPT:1/1\n"},
    {"bolt", "Name:Test Bolt\nManaCost:G\nTypes:Instant\nA:SP$ DealDamage | Cost$ G | NumDmg$ 1\n"},
    {"drum", "Name:Test Drum\nManaCost:1\nTypes:Artifact\n"
             "A:AB$ Mana | Cost$ T tapXType<1/Creature> | Produced$ Any\n"},
    {"settlement", "Name:Test Settlement\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ C\n"
                   "A:AB$ Mana | Cost$ T tapXType<1/Creature> | Produced$ Any\n"},
    {"sentinel", "Name:Test Sentinel\nManaCost:G\nTypes:Creature Elf\nPT:1/2\n"
                 "A:AB$ Mana | Cost$ T tapXType<1/Creature> | Produced$ G\n"},
    {"hastegiver", "Name:Test Hastegiver\nManaCost:G\nTypes:Creature Elf\nPT:1/2\n"
                   "S:Mode$ ActivateAbilityAsIfHaste | ValidCard$ Creature.YouCtrl | Description$ x\n"},
    {"hasty", "Name:Test Hasty\nManaCost:G\nTypes:Creature Elf\nPT:1/2\nK:Haste\n"
              "A:AB$ Mana | Cost$ T tapXType<1/Creature> | Produced$ G\n"},
    {"proto", "Name:Test Proto\nManaCost:U\nTypes:Artifact\n"
              "A:AB$ Mana | Cost$ T tapXType<1/Artifact;Creature/artifact or creature> | Produced$ C\n"},
    {"urza", "Name:Test Urza\nManaCost:2 U U\nTypes:Legendary Creature Human\nPT:1/4\n"
             "A:AB$ Mana | Cost$ tapXType<1/Artifact> | Produced$ U\n"},
    {"relic", "Name:Test Relic\nManaCost:1\nTypes:Artifact\n"
              "A:AB$ Mana | Cost$ tapXType<1/Artifact> | Produced$ U\n"},
    {"architect", "Name:Test Architect\nManaCost:1 U U\nTypes:Creature Vedalken\nPT:1/3\n"
                  "A:AB$ Mana | Cost$ tapXType<1/Creature.Blue> | Produced$ C | Amount$ 2 | "
                  "RestrictValid$ Spell.Artifact,Activated.Artifact+inZoneBattlefield\n"},
    {"pair", "Name:Test Pair\nManaCost:G\nTypes:Artifact\n"
             "A:AB$ Mana | Cost$ tapXType<2/Creature> | Produced$ Any\n"},
    {"watcher", "Name:Test Watcher\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"
                "T:Mode$ Taps | ValidCard$ Card.Self | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"cub", "Name:Test Cub\nManaCost:1 G\nTypes:Enchantment\n"
            "T:Mode$ TapsForMana | ValidCard$ Creature | Activator$ You | Execute$ TrigMana | "
            "TriggerZones$ Battlefield | Static$ True\n"
            "SVar:TrigMana:DB$ Mana | Produced$ G | Amount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear", "Test Bolt", "Test Drum", "Test Settlement", "Test Sentinel", "Test Hasty", "Test Hastegiver", "Test Proto",
          "Test Urza", "Test Relic", "Test Architect", "Test Pair", "Test Watcher", "Test Cub"}) {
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

class TapCostTest : public ::testing::Test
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

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += pool(player, QString::fromLatin1(name));
        }
        return n;
    }

    struct Tapped
    {
        Response::ResponseCode code;
        Response_TapForMana response;
        bool hasResponse = false;
    };

    static Tapped tap(Server_Player *player,
                      const Server_Card *card,
                      GameEventStorage &ges,
                      int ability = 0,
                      const QStringList &choice = {},
                      int pick = -1)
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        if (pick >= 0) {
            cmd.set_sacrifice_card_id(pick);
        }
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    Response::ResponseCode activate(Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        return players[0]->cmdActivateAbility(cmd, rc, ges);
    }

    void move(Server_Card *card, const char *from, const char *to)
    {
        CardToMove what;
        what.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], from), {&what}, zone(players[0], to), 0, 0),
                  Response::RespOk);
    }

    /// Puts @p n Forests on the battlefield and taps each for G: @p n mana in the pool.
    void floatMana(int n)
    {
        for (int i = 0; i < n; ++i) {
            GameEventStorage ges;
            ASSERT_EQ(tap(players[0], put(players[0], QStringLiteral("Forest")), ges).code, Response::RespOk);
        }
    }

    Response::ResponseCode tapAny(Server_Card *card, GameEventStorage &ges, int ability = 0)
    {
        return tap(players[0], card, ges, ability, {QStringLiteral("G")}).code;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static QString reasonOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        const auto notices = noticesOf(ges, type);
        return notices.isEmpty() ? QString() : QString::fromStdString(notices.first().reason());
    }

    struct Paid
    {
        Response::ResponseCode code = Response::RespOk;
        Response_PayCost response;
    };

    /// Command_PayCost for @p spell; @p tapIds are requested taps (ability 0, choice G).
    static Paid pay(Server_Player *player,
                    const Server_Card *spell,
                    GameEventStorage &ges,
                    bool preview = false,
                    const QList<int> &tapIds = {})
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_preview(preview);
        for (const int id : tapIds) {
            auto *source = cmd.add_sources();
            source->set_card_id(id);
            source->set_ability_index(0);
            source->add_choice("G");
        }
        ResponseContainer rc(0);
        Paid result;
        result.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
            result.response = *re;
        }
        return result;
    }

    /// The card ids of the sources a preview offers.
    static QList<int> offered(const Paid &paid)
    {
        QList<int> ids;
        for (const auto &source : paid.response.sources()) {
            ids.append(source.card_id());
        }
        return ids;
    }

    static std::string issuesOf(const Paid &paid)
    {
        std::string all = std::to_string(paid.code) + "/" + std::to_string(paid.response.status()) + ":";
        for (const std::string &issue : paid.response.issues()) {
            all += " [" + issue + "]";
        }
        return all;
    }

    static bool hasIssue(const Paid &paid, const QString &part)
    {
        for (const std::string &issue : paid.response.issues()) {
            if (QString::fromStdString(issue).contains(part)) {
                return true;
            }
        }
        return false;
    }

    static QList<int> candidatesOf(const Tapped &asked)
    {
        QList<int> ids;
        for (const int id : asked.response.sacrifice_candidates()) {
            ids.append(id);
        }
        return ids;
    }

    /// A tap that must be refused, tapping nothing and adding no mana.
    void expectRefused(const Server_Card *source, int pick, const QString &reason)
    {
        const int before = totalPool(players[0]);
        GameEventStorage ges;
        EXPECT_NE(tap(players[0], source, ges, 0, {QStringLiteral("G")}, pick).code, Response::RespOk);
        EXPECT_TRUE(reasonOf(ges, Event_GameLogNotice::MANA_REFUSED).contains(reason))
            << reasonOf(ges, Event_GameLogNotice::MANA_REFUSED).toStdString();
        EXPECT_EQ(totalPool(players[0]), before);
    }
};

} // namespace

TEST_F(TapCostTest, AsksWhichCreatureThenTapsBothAndUndoUntapsBoth)
{
    startGame();
    Server_Card *drum = put(players[0], QStringLiteral("Test Drum"));
    put(players[0], QStringLiteral("Forest"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    put(players[1], QStringLiteral("Test Bear"));
    ASSERT_TRUE(bear->getSummoningSick()) << "CR 302.6: a sick creature may still be tapped for this cost";

    GameEventStorage colour;
    const Tapped first = tap(players[0], drum, colour);
    ASSERT_EQ(first.code, Response::RespOk);
    ASSERT_TRUE(first.response.needs_choice());
    ASSERT_EQ(first.response.detailed_options_size(), 5) << "the colour is asked first";
    EXPECT_EQ(first.response.detailed_options(0).sacrifice_cost(), "untapped Creature");

    GameEventStorage ask;
    const Tapped asked = tap(players[0], drum, ask, 0, {QStringLiteral("R")});
    ASSERT_EQ(asked.code, Response::RespOk);
    ASSERT_TRUE(asked.response.needs_choice());
    EXPECT_EQ(candidatesOf(asked), QList<int>{bear->getId()}) << "not the drum, the land or the opponent's creature";
    EXPECT_FALSE(drum->getTapped());
    EXPECT_FALSE(bear->getTapped());
    EXPECT_EQ(totalPool(players[0]), 0);

    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], drum, ges, 0, {QStringLiteral("R")}, bear->getId()).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], QStringLiteral("r")), 1);
    EXPECT_EQ(totalPool(players[0]), 1);
    EXPECT_TRUE(drum->getTapped());
    EXPECT_TRUE(bear->getTapped());
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(bear->getId()), bear) << "tapped, not sacrificed";
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());

    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_FALSE(drum->getTapped());
    EXPECT_FALSE(bear->getTapped());
    EXPECT_EQ(totalPool(players[0]), 0);
}

TEST_F(TapCostTest, UndoIsRefusedOnceThePickWasUntapped)
{
    startGame();
    Server_Card *drum = put(players[0], QStringLiteral("Test Drum"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], drum, ges, 0, {QStringLiteral("R")}, bear->getId()).code, Response::RespOk);
    bear->setTapped(false);
    GameEventStorage undo;
    EXPECT_NE(undoMana(players[0], undo), Response::RespOk);
    EXPECT_TRUE(drum->getTapped());
    EXPECT_EQ(totalPool(players[0]), 1);
}

TEST_F(TapCostTest, APickThatCannotPayIsRefusedAndChangesNothing)
{
    startGame();
    Server_Card *drum = put(players[0], QStringLiteral("Test Drum"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    const QString cannot = QStringLiteral("can't be tapped for this cost");

    // Legal when it was asked, tapped by the time the answer comes. The second creature keeps the cost payable.
    Server_Card *watcher = put(players[0], QStringLiteral("Test Watcher"));
    GameEventStorage ask;
    ASSERT_EQ(candidatesOf(tap(players[0], drum, ask, 0, {QStringLiteral("G")})).size(), 2);
    bear->setTapped(true);
    expectRefused(drum, bear->getId(), cannot);

    Server_Card *forest = put(players[0], QStringLiteral("Forest"));
    expectRefused(drum, forest->getId(), cannot);

    // Ids are per player: look for an opponent's creature whose id is not one of the player's own candidates.
    Server_Card *foreign = put(players[1], QStringLiteral("Test Bear"));
    ASSERT_NE(foreign->getId(), watcher->getId());
    expectRefused(drum, foreign->getId(), cannot);

    watcher->setTapped(true);
    expectRefused(drum, -1, QStringLiteral("you control 0 it can tap, not 1 (untapped Creature)"));
    EXPECT_FALSE(drum->getTapped());
    EXPECT_FALSE(forest->getTapped());
    EXPECT_FALSE(foreign->getTapped());
}

TEST_F(TapCostTest, WithTheTapSymbolTheSourceCannotPayForItself)
{
    startGame();
    Server_Card *proto = put(players[0], QStringLiteral("Test Proto"));
    expectRefused(proto, -1, QStringLiteral("you control 0 it can tap, not 1 (untapped artifact or creature)"));
    Server_Card *drum = put(players[0], QStringLiteral("Test Drum"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    expectRefused(proto, proto->getId(), QStringLiteral("can't be tapped for this cost"));
    GameEventStorage ask;
    const QList<int> offeredIds = candidatesOf(tap(players[0], proto, ask));
    EXPECT_EQ(offeredIds.size(), 2) << "`Artifact;Creature` takes either";
    EXPECT_TRUE(offeredIds.contains(drum->getId()));
    EXPECT_TRUE(offeredIds.contains(bear->getId()));
}

TEST_F(TapCostTest, SummoningSicknessStopsOnlyTheSourcesOwnTapSymbol)
{
    startGame();
    Server_Card *sentinel = put(players[0], QStringLiteral("Test Sentinel"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    expectRefused(sentinel, bear->getId(), QStringLiteral("summoning sickness"));
    EXPECT_FALSE(bear->getTapped());

    Server_Card *hasty = put(players[0], QStringLiteral("Test Hasty"));
    GameEventStorage fast;
    EXPECT_EQ(tap(players[0], hasty, fast, 0, {}, bear->getId()).code, Response::RespOk);
    bear->setTapped(false);

    sentinel->setSummoningSick(false);
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], sentinel, ges, 0, {}, bear->getId()).code, Response::RespOk);
    EXPECT_TRUE(sentinel->getTapped());
    EXPECT_TRUE(bear->getTapped());
}

TEST_F(TapCostTest, ActivateAbilityAsIfHasteLiftsTheSourcesOwnSickness)
{
    startGame();
    Server_Card *sentinel = put(players[0], QStringLiteral("Test Sentinel"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    expectRefused(sentinel, bear->getId(), QStringLiteral("summoning sickness"));
    put(players[0], QStringLiteral("Test Hastegiver"));
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], sentinel, ges, 0, {}, bear->getId()).code, Response::RespOk);
    EXPECT_TRUE(sentinel->getTapped());
}

TEST_F(TapCostTest, ActivateAbilityAsIfHasteOnlyCoversTheControllersCreatures)
{
    startGame();
    Server_Card *sentinel = put(players[0], QStringLiteral("Test Sentinel"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    put(players[1], QStringLiteral("Test Hastegiver"));
    expectRefused(sentinel, bear->getId(), QStringLiteral("summoning sickness"));
}

TEST_F(TapCostTest, WithoutTheTapSymbolOnlyThePickIsTapped)
{
    startGame();
    Server_Card *urza = put(players[0], QStringLiteral("Test Urza"));
    Server_Card *drum = put(players[0], QStringLiteral("Test Drum"));
    put(players[0], QStringLiteral("Test Cub"));
    ASSERT_TRUE(urza->getSummoningSick()) << "no {T} in its cost, so sickness does not matter";
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], urza, ges, 0, {}, drum->getId()).code, Response::RespOk);
    EXPECT_TRUE(drum->getTapped());
    EXPECT_FALSE(urza->getTapped());
    EXPECT_EQ(pool(players[0], QStringLiteral("u")), 1);
    EXPECT_EQ(totalPool(players[0]), 1) << "no creature was tapped for mana (CR 106.12), so no bonus mana";
    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_FALSE(drum->getTapped());

    // An untapped source that matches may pay for itself.
    drum->setTapped(true);
    Server_Card *relic = put(players[0], QStringLiteral("Test Relic"));
    GameEventStorage ask;
    EXPECT_EQ(candidatesOf(tap(players[0], relic, ask)), QList<int>{relic->getId()});
    GameEventStorage self;
    ASSERT_EQ(tap(players[0], relic, self, 0, {}, relic->getId()).code, Response::RespOk);
    EXPECT_TRUE(relic->getTapped());
    GameEventStorage again;
    ASSERT_EQ(undoMana(players[0], again), Response::RespOk);
    EXPECT_FALSE(relic->getTapped());
    EXPECT_EQ(totalPool(players[0]), 0);
}

TEST_F(TapCostTest, ThePickBecomesTappedForTriggersAndUndoWithdrawsTheOffer)
{
    startGame();
    Server_Card *drum = put(players[0], QStringLiteral("Test Drum"));
    Server_Card *watcher = put(players[0], QStringLiteral("Test Watcher"));
    GameCommand command;
    auto *tapFor = command.MutableExtension(Command_TapForMana::ext);
    tapFor->set_card_id(drum->getId());
    tapFor->set_ability_index(0);
    tapFor->add_choice("G");
    tapFor->set_sacrifice_card_id(watcher->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    EXPECT_TRUE(watcher->getTapped());
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::TRIGGER_OFFERED).size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_FALSE(watcher->getTapped());
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
}

TEST_F(TapCostTest, TheAutoPayerNeverUsesIt)
{
    startGame();
    Server_Card *drum = put(players[0], QStringLiteral("Test Drum"));
    put(players[0], QStringLiteral("Test Urza"));
    put(players[0], QStringLiteral("Test Bear"));
    EXPECT_TRUE(ManaTapper(game, players[0], server.library).sources().isEmpty());

    Server_Card *settlement = put(players[0], QStringLiteral("Test Settlement"));
    const QList<ManaSource> sources = ManaTapper(game, players[0], server.library).sources();
    ASSERT_EQ(sources.size(), 1);
    EXPECT_EQ(sources.first().cardId, settlement->getId());
    EXPECT_EQ(sources.first().produces, QStringLiteral("C")) << "only its plain ability";

    Server_Card *bolt = put(players[0], QStringLiteral("Test Bolt"), ZoneNames::STACK);
    GameEventStorage preview;
    EXPECT_EQ(offered(pay(players[0], bolt, preview, true)), QList<int>{settlement->getId()});
    GameEventStorage asked;
    pay(players[0], bolt, asked, false, {drum->getId()});
    EXPECT_FALSE(drum->getTapped()) << "a requested source whose cost needs a pick is refused in a payment";
    EXPECT_EQ(totalPool(players[0]), 0);
}

TEST_F(TapCostTest, APlainAbilityOfTheSameLandStaysPickable)
{
    startGame();
    Server_Card *settlement = put(players[0], QStringLiteral("Test Settlement"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    GameEventStorage any;
    const Tapped both = tap(players[0], settlement, any, -1);
    ASSERT_TRUE(both.response.needs_choice());
    ASSERT_EQ(both.response.detailed_options_size(), 6);
    EXPECT_EQ(both.response.detailed_options(0).mana(), "C");
    EXPECT_EQ(both.response.detailed_options(0).sacrifice_cost(), "");
    EXPECT_EQ(both.response.detailed_options(1).ability_index(), 1);
    EXPECT_EQ(both.response.detailed_options(1).sacrifice_cost(), "untapped Creature");
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], settlement, ges, 0).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], QStringLiteral("x")), 1);
    EXPECT_FALSE(bear->getTapped());
}

TEST_F(TapCostTest, RestrictedManaKeepsItsRestriction)
{
    startGame();
    Server_Card *architect = put(players[0], QStringLiteral("Test Architect"));
    put(players[0], QStringLiteral("Test Bear"));
    GameEventStorage ask;
    const Tapped asked = tap(players[0], architect, ask);
    EXPECT_EQ(candidatesOf(asked), QList<int>{architect->getId()}) << "only the blue creature";
    EXPECT_TRUE(asked.response.restriction_not_tracked());
    GameEventStorage ges;
    const Tapped done = tap(players[0], architect, ges, 0, {}, architect->getId());
    ASSERT_EQ(done.code, Response::RespOk);
    EXPECT_TRUE(done.response.restriction_not_tracked());
    EXPECT_EQ(pool(players[0], QStringLiteral("x")), 2);
}

TEST_F(TapCostTest, TappingSeveralTapsEachPickAndRefusesTooFew)
{
    startGame();
    Server_Card *pair = put(players[0], QStringLiteral("Test Pair"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));

    // tapXType<2/Creature> with only one creature: refused, nothing tapped.
    GameEventStorage short_;
    EXPECT_EQ(tap(players[0], pair, short_, 0, {}, bear->getId()).code, Response::RespContextError);
    EXPECT_FALSE(bear->getTapped());
    EXPECT_FALSE(pair->getTapped());

    // Two creatures pay it: both are tapped (the source has no {T}) and one mana is added.
    Server_Card *watcher = put(players[0], QStringLiteral("Test Watcher"));
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], pair, ges, 0,
                  {QStringLiteral("R"), QString::number(bear->getId()), QString::number(watcher->getId())})
                  .code,
              Response::RespOk);
    EXPECT_TRUE(bear->getTapped());
    EXPECT_TRUE(watcher->getTapped());
    EXPECT_FALSE(pair->getTapped());
    EXPECT_EQ(pool(players[0], QStringLiteral("r")), 1);

    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_FALSE(bear->getTapped());
    EXPECT_FALSE(watcher->getTapped());
    EXPECT_EQ(totalPool(players[0]), 0);
}

TEST(TapCostParse, OneReadablePermanentIsSupportedAndTheRestNamesThePart)
{
    const auto reasons = [](const QString &cost) {
        const rules::CardScript script = rules::CardScript::parse(
            QStringLiteral("Name:R\nTypes:Artifact\nA:AB$ Mana | Cost$ %1 | Produced$ C\n").arg(cost));
        return rules::manaAbilityReasons(script.faces[0], 0);
    };
    for (const char *cost :
         {"T tapXType<1/Creature>", "T tapXType<2/Creature>", "T tapXType<1/Permanent>",
          "T tapXType<1/Creature;Artifact/artifact or creature>", "tapXType<1/Artifact>", "tapXType<1/Creature.Blue>",
          "tapXType<1/Druid>", "tapXType<1/Artifact.!token/nontoken artifact>",
          "tapXType<1/Creature.Legendary/untapped legendary creature>"}) {
        EXPECT_TRUE(reasons(QString::fromLatin1(cost)).isEmpty())
            << cost << ": " << reasons(QString::fromLatin1(cost)).join(' ').toStdString();
    }
    for (const char *part : {"tapXType<X/Card.token/token>", "tapXType<1/Creature.Mystery>", "tapXType<1/CARDNAME>"}) {
        EXPECT_EQ(reasons(QStringLiteral("T ") + QString::fromLatin1(part)),
                  QStringList{QStringLiteral("mana-cost:") + QString::fromLatin1(part)});
    }
    EXPECT_EQ(reasons(QStringLiteral("T tapXType<1/Creature> Sac<1/Artifact>")),
              QStringList{QStringLiteral("mana-cost:tapXType<1/Creature>")});
}
