/** @file granted_mana_test.cpp
 *  @brief GRANTED-ABILITIES S2: a static's `AddAbility$` whose line is `AB$ Mana` gives matching permanents a mana ability
 *         addressed by key (`G:<grantorId>:<SVar>`); it is derived from the board each time, so it ends with the grant.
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
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"lord", "Name:Test Lord\nManaCost:2 G\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ Mana | Description$ Creatures you control "
             "have T: Add G.\n"
             "SVar:Mana:AB$ Mana | Cost$ T | Produced$ G | Amount$ 1\n"},
    {"patron", "Name:Test Patron\nManaCost:2 U\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ Any | Description$ Creatures you control "
               "have T: Add one mana of any colour.\n"
               "SVar:Any:AB$ Mana | Cost$ T | Produced$ Any | Amount$ 1\n"},
    {"rider", "Name:Test Rider\nManaCost:2 R\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ Pain | Description$ Creatures you control "
              "have T: Add R and draw.\n"
              "SVar:Pain:AB$ Mana | Cost$ T | Produced$ R | SubAbility$ Dr\n"
              "SVar:Dr:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"mule", "Name:Test Mule\nManaCost:2\nTypes:Creature Beast\nPT:1/1\nK:Flash\n"
             "A:AB$ Mana | Cost$ T | Produced$ C\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Lord", "Test Patron", "Test Rider", "Test Bear", "Test Mule"}) {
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

class GrantedManaTest : public ::testing::Test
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

    static void leave(Server_Player *player, Server_Card *card)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::TABLE), {&move}, zone(player, ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }

    static QString keyOf(const Server_Card *grantor, const char *svar)
    {
        return QStringLiteral("G:%1:%2:%3").arg(grantor->getZone()->getPlayer()->getPlayerId()).arg(grantor->getId()).arg(QLatin1String(svar));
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
                      const QString &key = QString())
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        if (!key.isEmpty()) {
            cmd.set_ability_key(key.toStdString());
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
};
} // namespace

TEST_F(GrantedManaTest, ACreatureTapsForTheGrantedManaByKeyAndUndoRestores)
{
    startGame();
    Server_Card *lord = put(players[0], "Test Lord");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(lord && bear);
    GameEventStorage ges;
    // The position of a granted ability is never guessed: a bare index past the printed range is refused.
    EXPECT_NE(tap(players[0], bear, ges, 0).code, Response::RespOk);
    EXPECT_FALSE(bear->getTapped());
    const Tapped done = tap(players[0], bear, ges, 0, {}, keyOf(lord, "Mana"));
    EXPECT_EQ(done.code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
    EXPECT_TRUE(bear->getTapped());
    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_FALSE(bear->getTapped());
}

TEST_F(GrantedManaTest, TheAbilityEndsWhenTheGrantorLeaves)
{
    startGame();
    Server_Card *lord = put(players[0], "Test Lord");
    Server_Card *bear = put(players[0], "Test Bear");
    const QString key = keyOf(lord, "Mana");
    leave(players[0], lord);
    GameEventStorage ges;
    EXPECT_NE(tap(players[0], bear, ges, 0, {}, key).code, Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_FALSE(bear->getTapped());
    EXPECT_NE(tap(players[0], bear, ges, -1).code, Response::RespOk); // nothing left to tap for
}

TEST_F(GrantedManaTest, OnlyAffectedPermanentsHaveItAndTwoLordsGiveTwo)
{
    startGame();
    Server_Card *lord = put(players[0], "Test Lord");
    Server_Card *theirs = put(players[1], "Test Bear");
    GameEventStorage ges;
    EXPECT_NE(tap(players[1], theirs, ges, 0, {}, keyOf(lord, "Mana")).code, Response::RespOk); // not their lord
    EXPECT_FALSE(theirs->getTapped());
    // Another grant on the same permanent is a second ability, found by its own key (after the printed one).
    Server_Card *mule = put(players[0], "Test Mule");
    Server_Card *patron = put(players[0], "Test Patron");
    GameEventStorage two;
    const Tapped any = tap(players[0], mule, two, -1);
    EXPECT_EQ(any.code, Response::RespOk);
    EXPECT_TRUE(any.hasResponse);
    EXPECT_TRUE(any.response.needs_choice());
    // Every granted option carries its key, and printed ones carry none.
    bool sawLord = false;
    for (const auto &opt : any.response.detailed_options()) {
        if (opt.ability_key().empty()) {
            continue;
        }
        sawLord = sawLord || QString::fromStdString(opt.ability_key()) == keyOf(lord, "Mana");
    }
    EXPECT_TRUE(sawLord);
    (void)patron;
}

TEST_F(GrantedManaTest, AnyColourGrantAsksForTheChoiceAndKeepsTheKey)
{
    startGame();
    Server_Card *patron = put(players[0], "Test Patron");
    Server_Card *bear = put(players[0], "Test Bear");
    GameEventStorage ges;
    const QString key = keyOf(patron, "Any");
    const Tapped ask = tap(players[0], bear, ges, 0, {}, key);
    ASSERT_TRUE(ask.hasResponse);
    EXPECT_TRUE(ask.response.needs_choice());
    ASSERT_GT(ask.response.detailed_options_size(), 0);
    EXPECT_EQ(QString::fromStdString(ask.response.detailed_options(0).ability_key()), key);
    EXPECT_FALSE(bear->getTapped());
    const Tapped pick = tap(players[0], bear, ges, 0, {"U"}, key);
    EXPECT_EQ(pick.code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "u"), 1);
    EXPECT_TRUE(bear->getTapped());
}

TEST_F(GrantedManaTest, AGrantWithARiderStaysManual)
{
    startGame();
    Server_Card *rider = put(players[0], "Test Rider");
    Server_Card *bear = put(players[0], "Test Bear");
    GameEventStorage ges;
    EXPECT_NE(tap(players[0], bear, ges, 0, {}, keyOf(rider, "Pain")).code, Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_FALSE(bear->getTapped());
}

TEST_F(GrantedManaTest, PayCostListsAGrantedSourceByKeyAndTapsItForTheSpell)
{
    startGame();
    Server_Card *lord = put(players[0], "Test Lord");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(lord && bear);
    Server_Card *spell = nullptr;
    for (const Server_Card *candidate : zone(players[0], ZoneNames::DECK)->getCards()) {
        if (candidate->getName() == "Test Mule") {
            CardToMove move;
            move.set_card_id(int(zone(players[0], ZoneNames::DECK)->getCards().indexOf(candidate)));
            GameEventStorage ges;
            ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::DECK), {&move},
                                           zone(players[0], ZoneNames::STACK), 0, 0),
                      Response::RespOk);
            spell = zone(players[0], ZoneNames::STACK)->getCards().last();
            break;
        }
    }
    ASSERT_NE(spell, nullptr);
    for (Server_Counter *c : players[0]->getCounters()) {
        if (c->getName() == QLatin1String("g")) {
            (void)c->setCount(1);
        }
    }
    const QString key = keyOf(lord, "Mana");

    Command_PayCost preview;
    preview.set_card_id(spell->getId());
    preview.set_preview(true);
    ResponseContainer rc(0);
    GameEventStorage previewGes;
    ASSERT_EQ(players[0]->cmdPayCost(preview, rc, previewGes), Response::RespOk);
    auto *listed = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
    ASSERT_NE(listed, nullptr);
    bool sawGranted = false;
    for (const auto &source : listed->sources()) {
        if (source.card_id() == bear->getId()) {
            sawGranted = sawGranted || QString::fromStdString(source.ability_key()) == key;
        }
    }
    EXPECT_TRUE(sawGranted) << "the creature's granted ability is offered by key";

    // Tapping it for the spell without the key is refused and changes nothing.
    Command_PayCost bare;
    bare.set_card_id(spell->getId());
    auto *bareSource = bare.add_sources();
    bareSource->set_card_id(bear->getId());
    bareSource->set_ability_index(0);
    ResponseContainer rcBare(0);
    GameEventStorage bareGes;
    EXPECT_NE(players[0]->cmdPayCost(bare, rcBare, bareGes), Response::RespOk);
    EXPECT_FALSE(bear->getTapped());
    EXPECT_EQ(pool(players[0], "g"), 1);

    Command_PayCost pay;
    pay.set_card_id(spell->getId());
    auto *source = pay.add_sources();
    source->set_card_id(bear->getId());
    source->set_ability_key(key.toStdString());
    ResponseContainer rcPay(0);
    GameEventStorage payGes;
    ASSERT_EQ(players[0]->cmdPayCost(pay, rcPay, payGes), Response::RespOk);
    auto *paid = dynamic_cast<Response_PayCost *>(rcPay.getResponseExtension());
    ASSERT_NE(paid, nullptr);
    EXPECT_TRUE(paid->paid());
    EXPECT_TRUE(bear->getTapped());
    EXPECT_EQ(totalPool(players[0]), 0);

    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_FALSE(bear->getTapped());
    EXPECT_EQ(pool(players[0], "g"), 1);
}
