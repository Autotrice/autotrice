/** @file t8_688_continuous_effect_parameters_test.cpp
 *  @brief Continuous AddAbility$ whose granted cost is `Q` or a removal of the receiver's own counters.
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

#include <QFile>
#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_grant.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Sporoloth Ancient's static.
    {"spore", "Name:Test SporeGrant\nManaCost:2\nTypes:Artifact\nS:Mode$ Continuous | Affected$ Creature.YouCtrl | "
              "AddAbility$ Make\nSVar:Make:AB$ Token | Cost$ SubCounter<2/SPORE> | TokenScript$ g_1_1_saproling | "
              "TokenOwner$ You\n"},
    // A grant whose cost also sacrifices the receiver (refused with a granted self-cost).
    {"sacspore",
     "Name:Test SacSporeGrant\nManaCost:2\nTypes:Artifact\nS:Mode$ Continuous | Affected$ Creature.YouCtrl | "
     "AddAbility$ MakeSac\nSVar:MakeSac:AB$ Token | Cost$ SubCounter<2/SPORE> Sac<1/CARDNAME> | "
     "TokenScript$ g_1_1_saproling | TokenOwner$ You\n"},
    {"sacuntap",
     "Name:Test SacUntapGrant\nManaCost:2\nTypes:Artifact\nS:Mode$ Continuous | Affected$ Creature.YouCtrl | "
     "AddAbility$ UntapSac\nSVar:UntapSac:AB$ Token | Cost$ Q Sac<1/CARDNAME> | "
     "TokenScript$ g_1_1_saproling | TokenOwner$ You\n"},
    // A creature that says so when it taps or gets a counter.
    {"watcher", "Name:Test Watcher\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                "T:Mode$ Taps | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                "T:Mode$ CounterAddedOnce | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // Umbral Mantle.
    {"mantle", "Name:Test Mantle\nManaCost:3\nTypes:Artifact Equipment\nK:Equip:0\nS:Mode$ Continuous | "
               "AffectedDefined$ Equipped | AddAbility$ Untap\nSVar:Untap:AB$ Pump | Cost$ 3 Q | NumAtt$ +2 | "
               "NumDef$ +2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear", "Test SporeGrant", "Test Mantle", "Test SacSporeGrant", "Test SacUntapGrant", "Test Watcher"}) {
        for (int i = 0; i < 10; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ContinuousEffectParametersTest : public ::testing::Test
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
        server.library.addTokenScript("g_1_1_saproling", "Name:Saproling Token\nManaCost:no cost\nColors:green\n"
                                                         "Types:Creature Saproling\nPT:1/1\n");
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

    static void attachTo(Server_Card *equipment, Server_Card *host)
    {
        Command_AttachCard attach;
        attach.set_start_zone(ZoneNames::TABLE);
        attach.set_card_id(equipment->getId());
        attach.set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        attach.set_target_zone(ZoneNames::TABLE);
        attach.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(equipment->getZone()->getPlayer()->cmdAttachCard(attach, rc, ges), Response::RespOk);
    }

    static void addMana(Server_Player *player, QChar letter, int amount)
    {
        const int id = ManaTapper::counterIdFor(player, letter);
        const Server_Counter *counter = player->getCounters().value(id, nullptr);
        ASSERT_NE(counter, nullptr);
        Command_SetCounter cmd;
        cmd.set_counter_id(id);
        cmd.set_value(counter->getCount() + amount);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdSetCounter(cmd, rc, ges), Response::RespOk);
    }

    static int manaOf(Server_Player *player, QChar letter)
    {
        return player->getCounters().value(ManaTapper::counterIdFor(player, letter))->getCount();
    }

    Response::ResponseCode activate(Server_Card *card, const Server_Card *grantor, const char *svar, bool pay)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_key(
            QStringLiteral("G:%1:%2:%3").arg(players[0]->getPlayerId()).arg(grantor->getId()).arg(svar).toStdString());
        cmd.set_pay_cost(pay);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdActivateAbility(cmd, rc, ges);
    }

    Response::ResponseCode undoMana()
    {
        Command_UndoMana undo;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdUndoMana(undo, rc, ges);
    }

    /// Cards on @p player's stack that are not the granted ability itself: triggers an event put there.
    static int triggersOnStack(Server_Player *player)
    {
        int n = 0;
        for (const Server_Card *c : zone(player, ZoneNames::STACK)->getCards()) {
            if (!(c->isOfferedAbility() && c->getOfferedAbility() == rules::kGrantedAbilityOffer)) {
                ++n;
            }
        }
        return n;
    }

    static bool stackEmpty(Server_Player *player)
    {
        return zone(player, ZoneNames::STACK)->getCards().isEmpty();
    }
};

TEST_F(ContinuousEffectParametersTest, GrantedSporeCostRemovesTheCountersAndUndoPutsThemBack)
{
    for (const bool pay : {true, false}) {
        SCOPED_TRACE(pay);
        delete game;
        startGame();
        const Server_Card *grantor = put(players[0], "Test SporeGrant");
        Server_Card *bear = put(players[0], "Test Bear");
        const int spore = bear->counterIdForType(QStringLiteral("SPORE"));
        bear->setCounter(spore, 3);
        // A cost with nothing to choose is paid with or without pay_cost, so the ability is never free (#3026).
        ASSERT_EQ(activate(bear, grantor, "Make", pay), Response::RespOk);
        EXPECT_EQ(bear->getCounter(spore), 1);
        EXPECT_FALSE(stackEmpty(players[0]));
        ASSERT_EQ(undoMana(), Response::RespOk);
        EXPECT_EQ(bear->getCounter(spore), 3);
    }
}

TEST_F(ContinuousEffectParametersTest, GrantedSporeCostWithTooFewCountersIsRefused)
{
    startGame();
    const Server_Card *grantor = put(players[0], "Test SporeGrant");
    Server_Card *bear = put(players[0], "Test Bear");
    const int spore = bear->counterIdForType(QStringLiteral("SPORE"));
    bear->setCounter(spore, 1);
    for (const bool pay : {true, false}) {
        EXPECT_NE(activate(bear, grantor, "Make", pay), Response::RespOk);
        EXPECT_EQ(bear->getCounter(spore), 1);
        EXPECT_TRUE(stackEmpty(players[0]));
    }
}

TEST_F(ContinuousEffectParametersTest, GrantedUntapCostUntapsTheCreatureAndUndoTapsItAgain)
{
    startGame();
    const Server_Card *mantle = put(players[0], "Test Mantle");
    Server_Card *bear = put(players[0], "Test Bear");
    attachTo(const_cast<Server_Card *>(mantle), bear);
    bear->setSummoningSick(false);
    bear->setTapped(true);
    addMana(players[0], 'G', 3);
    ASSERT_EQ(activate(bear, mantle, "Untap", true), Response::RespOk);
    EXPECT_FALSE(bear->getTapped());
    EXPECT_EQ(manaOf(players[0], 'G'), 0);
    ASSERT_EQ(undoMana(), Response::RespOk);
    EXPECT_TRUE(bear->getTapped());
    EXPECT_EQ(manaOf(players[0], 'G'), 3);
}

TEST_F(ContinuousEffectParametersTest, GrantedUntapCostNeedsATappedCreatureThatIsNotSick)
{
    startGame();
    const Server_Card *mantle = put(players[0], "Test Mantle");
    Server_Card *bear = put(players[0], "Test Bear");
    attachTo(const_cast<Server_Card *>(mantle), bear);
    addMana(players[0], 'G', 3);
    bear->setSummoningSick(false);
    EXPECT_NE(activate(bear, mantle, "Untap", true), Response::RespOk); // untapped
    bear->setTapped(true);
    bear->setSummoningSick(true);
    EXPECT_NE(activate(bear, mantle, "Untap", true), Response::RespOk); // CR 302.6
    EXPECT_TRUE(bear->getTapped());
    EXPECT_EQ(manaOf(players[0], 'G'), 3);
    EXPECT_TRUE(stackEmpty(players[0]));
}

TEST_F(ContinuousEffectParametersTest, UndoOfAGrantedCostRaisesNoTapOrCounterTriggers)
{
    startGame();
    const Server_Card *spore = put(players[0], "Test SporeGrant");
    const Server_Card *mantle = put(players[0], "Test Mantle");
    Server_Card *watcher = put(players[0], "Test Watcher");
    attachTo(const_cast<Server_Card *>(mantle), watcher);
    watcher->setSummoningSick(false);
    const int sporeId = watcher->counterIdForType(QStringLiteral("SPORE"));
    watcher->setCounter(sporeId, 3);
    const int life = players[0]->getLifeTotal();

    // The counter payment: undoing it puts the counters back, which is not "a counter was put on it".
    ASSERT_EQ(activate(watcher, spore, "Make", true), Response::RespOk);
    ASSERT_EQ(undoMana(), Response::RespOk);
    EXPECT_EQ(watcher->getCounter(sporeId), 3);
    EXPECT_EQ(triggersOnStack(players[0]), 0);
    EXPECT_EQ(players[0]->getLifeTotal(), life);

    // The untap payment: undoing it taps the creature again, which is not "it became tapped".
    watcher->setTapped(true);
    addMana(players[0], 'G', 3);
    ASSERT_EQ(activate(watcher, mantle, "Untap", true), Response::RespOk);
    ASSERT_EQ(undoMana(), Response::RespOk);
    EXPECT_TRUE(watcher->getTapped());
    EXPECT_EQ(triggersOnStack(players[0]), 0);
    EXPECT_EQ(players[0]->getLifeTotal(), life);
}

TEST_F(ContinuousEffectParametersTest, GrantedSelfCostWithSacrificeOfTheSourceIsRefusedBeforeAnythingChanges)
{
    for (const char *grant : {"Test SacSporeGrant", "Test SacUntapGrant"}) {
        SCOPED_TRACE(grant);
        const bool untap = qstrcmp(grant, "Test SacUntapGrant") == 0;
        for (const bool pay : {true, false}) {
            SCOPED_TRACE(pay);
            delete game;
            startGame();
            const Server_Card *grantor = put(players[0], grant);
            Server_Card *bear = put(players[0], "Test Bear");
            bear->setSummoningSick(false);
            const int spore = bear->counterIdForType(QStringLiteral("SPORE"));
            bear->setCounter(spore, 3);
            bear->setTapped(true);
            EXPECT_NE(activate(bear, grantor, untap ? "UntapSac" : "MakeSac", pay), Response::RespOk);
            EXPECT_EQ(bear->getZone(), zone(players[0], ZoneNames::TABLE));
            EXPECT_TRUE(bear->getTapped());
            EXPECT_EQ(bear->getCounter(spore), 3);
            EXPECT_TRUE(stackEmpty(players[0]));
            EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
        }
    }
}

TEST_F(ContinuousEffectParametersTest, RealForgeScriptsNoLongerVetoTheGrant)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    for (const char *path : {"s/sporoloth_ancient.txt", "u/umbral_mantle.txt"}) {
        SCOPED_TRACE(path);
        QFile file(folder + '/' + path);
        ASSERT_TRUE(file.open(QIODevice::ReadOnly));
        const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(file.readAll()));
        for (const rules::CardFace &face : script.faces) {
            const rules::FaceSupport support = rules::checkSupport(face);
            EXPECT_FALSE(support.vetoed) << support.vetoReasons.join(", ").toStdString();
        }
    }
}

} // namespace
