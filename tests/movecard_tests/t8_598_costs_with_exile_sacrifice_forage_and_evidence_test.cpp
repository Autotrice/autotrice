/** @file t8_598_costs_with_exile_sacrifice_forage_and_evidence_test.cpp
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
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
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
    {"pasture", "Name:Test Pasture\nTypes:Land\n"
                "A:AB$ Mana | Cost$ T Sac<X/Goat> | Produced$ Any | Amount$ X | Defined$ You | SubAbility$ DBGainLife\n"
                "SVar:DBGainLife:DB$ GainLife | Defined$ You | LifeAmount$ X\n"
                "SVar:X:Count$xPaid\n"},
    {"goatland", "Name:Test Goatland\nTypes:Land Creature Goat\nPT:0/1\n"
                 "A:AB$ Mana | Cost$ T Sac<X/Goat> | Produced$ Any | Amount$ X | Defined$ You\n"
                 "SVar:X:Count$xPaid\n"},
    {"chain", "Name:Test Chain\nManaCost:2 G\nTypes:Enchantment\n"
              "A:AB$ Mana | Cost$ Exile<1/Creature> | Produced$ Any | Amount$ X | RestrictValid$ Spell.Creature\n"
              "SVar:X:Exiled$CardManaCost/Plus.1\n"},
    {"brute", "Name:Test Brute\nManaCost:2 G\nTypes:Creature Ogre\nPT:3/3\n"},
    {"goat", "Name:Test Goat\nManaCost:W\nTypes:Creature Goat\nPT:0/1\n"},
    {"drum", "Name:Test Drum\nManaCost:1\nTypes:Artifact\n"
             "A:AB$ Mana | Cost$ T tapXType<1/Creature> | Produced$ Any\n"},
    {"settlement", "Name:Test Settlement\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ C\n"
                   "A:AB$ Mana | Cost$ T tapXType<1/Creature> | Produced$ Any\n"},
    {"sentinel", "Name:Test Sentinel\nManaCost:G\nTypes:Creature Elf\nPT:1/2\n"
                 "A:AB$ Mana | Cost$ T tapXType<1/Creature> | Produced$ G\n"},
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
    for (const char *name : {"Test Bear",       "Test Chain",     "Test Brute",    "Test Goat",    "Test Goat",
                             "Test Goat",       "Test Pasture",   "Test Goatland", "Test Bolt",    "Test Drum",
                             "Test Settlement", "Test Sentinel",  "Test Hasty",    "Test Proto",   "Test Urza",
                             "Test Relic",      "Test Architect", "Test Pair",     "Test Watcher", "Test Cub"}) {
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

    static void attachTo(Server_Card *attachment, Server_Card *host)
    {
        Command_AttachCard attach;
        attach.set_start_zone(ZoneNames::TABLE);
        attach.set_card_id(attachment->getId());
        attach.set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        attach.set_target_zone(ZoneNames::TABLE);
        attach.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(attachment->getZone()->getPlayer()->cmdAttachCard(attach, rc, ges), Response::RespOk);
        ASSERT_EQ(attachment->getParentCard(), host);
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

TEST_F(TapCostTest, SacrificingXGoatsAddsXManaGainsXLifeAndUndoRestoresAll)
{
    startGame();
    Server_Card *pasture = put(players[0], QStringLiteral("Test Pasture"));
    Server_Card *goatA = put(players[0], QStringLiteral("Test Goat"));
    Server_Card *goatB = put(players[0], QStringLiteral("Test Goat"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    const int life = players[0]->getLifeTotal();

    GameEventStorage ask;
    const Tapped asked = tap(players[0], pasture, ask, 0, {QStringLiteral("R")});
    ASSERT_EQ(asked.code, Response::RespOk);
    ASSERT_TRUE(asked.response.needs_choice());
    EXPECT_EQ(candidatesOf(asked), (QList<int>{goatA->getId(), goatB->getId()})) << "only Goats, not the Bear";

    GameEventStorage ges;
    const Tapped paid = tap(players[0], pasture, ges, 0,
                            {QString::number(goatA->getId()), QString::number(goatB->getId()), QStringLiteral("R")});
    ASSERT_EQ(paid.code, Response::RespOk) << reasonOf(ges, Event_GameLogNotice::MANA_REFUSED).toStdString();
    EXPECT_EQ(pool(players[0], QStringLiteral("r")), 2);
    EXPECT_EQ(totalPool(players[0]), 2);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 2);
    EXPECT_TRUE(pasture->getTapped());
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 2);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(bear->getId()), bear);

    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_EQ(players[0]->getLifeTotal(), life);
    EXPECT_FALSE(pasture->getTapped());
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
    int goats = 0;
    for (const Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        goats += c->getName() == QLatin1String("Test Goat") ? 1 : 0;
    }
    EXPECT_EQ(goats, 2);
}

TEST_F(TapCostTest, SacrificingXGoatsUndoReattachesWhatWasOnEverySacrificedGoat)
{
    startGame();
    Server_Card *pasture = put(players[0], QStringLiteral("Test Pasture"));
    Server_Card *goatA = put(players[0], QStringLiteral("Test Goat"));
    Server_Card *goatB = put(players[0], QStringLiteral("Test Goat"));
    Server_Card *bearA = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *bearB = put(players[0], QStringLiteral("Test Hasty"));
    attachTo(bearA, goatA);
    attachTo(bearB, goatB);

    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], pasture, ges, 0,
                  {QString::number(goatA->getId()), QString::number(goatB->getId()), QStringLiteral("R")})
                  .code,
              Response::RespOk);
    EXPECT_EQ(bearA->getParentCard(), nullptr);
    EXPECT_EQ(bearB->getParentCard(), nullptr);

    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
    ASSERT_NE(table->getCard(goatA->getId()), nullptr);
    ASSERT_NE(table->getCard(goatB->getId()), nullptr);
    EXPECT_EQ(table->getCard(bearA->getId())->getParentCard(), table->getCard(goatA->getId()));
    EXPECT_EQ(table->getCard(bearB->getId())->getParentCard(), table->getCard(goatB->getId()))
        << "the second sacrificed goat's attachment comes back too";
}

TEST_F(TapCostTest, SacrificingTheSourceAsALaterPickUndoesCleanly)
{
    startGame();
    Server_Card *goatland = put(players[0], QStringLiteral("Test Goatland"));
    goatland->setSummoningSick(false);
    Server_Card *goat = put(players[0], QStringLiteral("Test Goat"));

    GameEventStorage ges;
    const Tapped paid = tap(players[0], goatland, ges, 0,
                            {QString::number(goat->getId()), QString::number(goatland->getId()), QStringLiteral("R")});
    ASSERT_EQ(paid.code, Response::RespOk) << reasonOf(ges, Event_GameLogNotice::MANA_REFUSED).toStdString();
    EXPECT_EQ(totalPool(players[0]), 2);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 2);

    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
    int onTable = 0;
    for (const Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        onTable += c->getName().startsWith(QLatin1String("Test Goat")) ? 1 : 0;
    }
    EXPECT_EQ(onTable, 2);
}

TEST_F(TapCostTest, SacrificingXGoatsRefusesAPickThatIsNotAGoat)
{
    startGame();
    Server_Card *pasture = put(players[0], QStringLiteral("Test Pasture"));
    put(players[0], QStringLiteral("Test Goat"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    GameEventStorage ges;
    EXPECT_NE(tap(players[0], pasture, ges, 0, {QString::number(bear->getId()), QStringLiteral("R")}).code,
              Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_FALSE(pasture->getTapped());
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(bear->getId()), bear);
}

TEST_F(TapCostTest, ExilingACreatureAddsItsManaValuePlusOneAndUndoReturnsIt)
{
    startGame();
    Server_Card *chain = put(players[0], QStringLiteral("Test Chain"));
    put(players[0], QStringLiteral("Test Bear"));
    Server_Card *brute = put(players[0], QStringLiteral("Test Brute"));

    GameEventStorage ask;
    const Tapped asked = tap(players[0], chain, ask, 0, {QStringLiteral("R")});
    ASSERT_EQ(asked.code, Response::RespOk);
    ASSERT_TRUE(asked.response.needs_choice());
    EXPECT_EQ(candidatesOf(asked).size(), 2);

    GameEventStorage ges;
    const Tapped paid = tap(players[0], chain, ges, 0, {QStringLiteral("R")}, brute->getId());
    ASSERT_EQ(paid.code, Response::RespOk) << reasonOf(ges, Event_GameLogNotice::MANA_REFUSED).toStdString();
    EXPECT_EQ(totalPool(players[0]), 4) << "mana value 3 plus 1";
    ASSERT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().first()->getName(), QStringLiteral("Test Brute"));
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty()) << "exiled, not sacrificed";

    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());
    int brutes = 0;
    for (const Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        brutes += c->getName() == QLatin1String("Test Brute") ? 1 : 0;
    }
    EXPECT_EQ(brutes, 1);
}

TEST(SacXParse, OnlyThePlainManaPathReadsASacrificeOfX)
{
    const auto reasons = [](const QString &line) {
        const rules::CardScript script = rules::CardScript::parse(
            QStringLiteral("Name:R\nTypes:Artifact\nA:AB$ Mana | %1\nSVar:X:Count$xPaid\n").arg(line));
        return rules::manaAbilityReasons(script.faces[0], 0);
    };
    EXPECT_TRUE(reasons(QStringLiteral("Cost$ T Sac<X/Goat> | Produced$ Any | Amount$ X")).isEmpty());
    EXPECT_EQ(reasons(QStringLiteral("Cost$ T Sac<X/Goat> | Produced$ Any | Amount$ 2")),
              QStringList{QStringLiteral("mana-cost:Sac<X/Goat>")});
    // Radiant Lotus's shape targets, so the stack path would have to pay Sac<X>: still refused
    EXPECT_EQ(reasons(QStringLiteral("Cost$ T Sac<X/Artifact> | ValidTgts$ Player | Produced$ Any | Amount$ X")),
              QStringList{QStringLiteral("mana-cost:Sac<X/Artifact>")});
}
