/** @file counter_line_filters_test.cpp
 *  @brief #4372: a counter replacement line only touches the placements its own filters name: the affected card and its
 *         zone, the player, the counter type, who puts the counters and what makes them. A line the server can't apply
 *         refuses those placements with a notice and leaves every other one alone. Scripts are made-up cards.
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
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
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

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
    {"golem", "Name:Test Golem\nManaCost:2\nTypes:Artifact Creature Golem\nPT:2/2\n"},
    {"cub", "Name:Test Cub\nManaCost:2\nTypes:Creature Bear\nPT:0/0\nK:etbCounter:P1P1:2\n"},
    {"urn", "Name:Test Urn\nManaCost:2\nTypes:Artifact\nK:etbCounter:CHARGE:3\n"},
    {"hitter", "Name:Test Hitter\nManaCost:2 B\nTypes:Creature Human\nPT:2/2\n"
               "R:Event$ Moved | ActiveZones$ Battlefield | Origin$ Battlefield | Destination$ Graveyard | ValidLKI$ "
               "Creature.OppCtrl | ReplaceWith$ Exile\n"
               "SVar:Exile:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Battlefield | Destination$ Exile | "
               "RememberChanged$ True | SubAbility$ DBPutCounter\n"
               "SVar:DBPutCounter:DB$ PutCounter | Defined$ Remembered | CounterType$ HIT | SubAbility$ DBCleanup\n"
               "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    // Vorinclex, Monstrous Raider's lines: both are about permanents and players.
    {"raider", "Name:Test Raider\nManaCost:4 G G\nTypes:Creature Praetor\nPT:6/6\n"
               "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidSource$ You | ValidObject$ "
               "Permanent.inZoneBattlefield,Player | ReplaceWith$ DoubleCounters | Description$ x\n"
               "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidSource$ Opponent | ValidObject$ "
               "Permanent.inZoneBattlefield,Player | ReplaceWith$ HalfCounters | Description$ x\n"
               "SVar:DoubleCounters:DB$ ReplaceCounter | ValidSource$ You | Amount$ ReplaceCount$CounterNum/Twice\n"
               "SVar:HalfCounters:DB$ ReplaceCounter | ValidSource$ Opponent | Amount$ "
               "ReplaceCount$CounterNum/HalfDown\n"},
    // Zabaz, the Glimmerwasp's line: only a modular ability's counters.
    {"wasp", "Name:Test Wasp\nManaCost:1\nTypes:Artifact Creature Insect\nPT:1/1\n"
             "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCause$ Triggered.Modular | ValidCard$ "
             "Creature.YouCtrl+inZoneBattlefield | ValidCounterType$ P1P1 | ReplaceWith$ AddOneMoreCounter | "
             "Description$ x\n"
             "SVar:AddOneMoreCounter:DB$ ReplaceCounter | ValidCounterType$ P1P1 | ChooseCounter$ True | Amount$ X\n"
             "SVar:X:ReplaceCount$CounterNum/Plus.1\n"},
    // Melira, the Living Cure's line: only poison counters its controller gets.
    {"cure", "Name:Test Cure\nManaCost:G W\nTypes:Creature Human\nPT:3/3\n"
             "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidPlayer$ You | ValidCounterType$ POISON | "
             "ReplaceWith$ OnlyOnePoison | Description$ only one\n"
             "SVar:OnlyOnePoison:DB$ ReplaceCounter | ValidCounterType$ POISON | Amount$ 1 | "
             "SubAbility$ DBImmediateTrigger\n"
             "SVar:DBImmediateTrigger:DB$ ImmediateTrigger | Static$ True | Execute$ TrigEffect | "
             "AfterReplacement$ True\n"
             "SVar:TrigEffect:DB$ Effect | StaticAbilities$ NoMorePoison\n"
             "SVar:NoMorePoison:Mode$ CantPutCounter | ValidPlayer$ You | CounterType$ POISON\n"},
    // A line whose body the server can't apply, about its controller's creatures and +1/+1 counters.
    {"weird", "Name:Test Weird\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\n"
              "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl+inZoneBattlefield | "
              "ValidCounterType$ P1P1 | ReplaceWith$ Weird | Description$ odd\nSVar:Weird:DB$ Draw | NumCards$ 1\n"},
    {"grow", "Name:Test Grow\nManaCost:G\nTypes:Instant\n"
             "A:SP$ PutCounter | ValidTgts$ Permanent | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"charge", "Name:Test Charge\nManaCost:G\nTypes:Instant\n"
               "A:SP$ PutCounter | ValidTgts$ Permanent | CounterType$ CHARGE | CounterNum$ 1\n"},
    {"venom", "Name:Test Venom\nManaCost:B\nTypes:Sorcery\nA:SP$ Poison | ValidTgts$ Player | Num$ 2\n"},
    {"trainer",
     "Name:Test Trainer\nManaCost:1 G\nTypes:Creature Human\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ Train | "
     "TriggerDescription$ x\nSVar:Train:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"recomb", "Name:Test Recombiner\nManaCost:3\nTypes:Artifact Creature Construct\nPT:0/0\nK:Modular:3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        for (const auto &script : kScripts) {
            deck.addCard(QString::fromLatin1(script[1]).section('\n', 0, 0).mid(5), "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class CounterLineFiltersTest : public ::testing::Test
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

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &gec = item->getGameEvent();
            if (gec.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(gec.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static Server_Card *find(Server_Player *player, const char *zoneName, const QString &name)
    {
        const Server_CardZone *z = zone(player, zoneName);
        if (!z) {
            return nullptr;
        }
        for (Server_Card *card : z->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, commandRc, ges);
        ges.sendToGame(game);
        return response;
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

    ResponseContainer commandRc{0};

    Response::ResponseCode answerPrompt(Server_Player *player, std::initializer_list<unsigned> options)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending ? pending->promptId : 0);
        for (unsigned o : options) {
            cmd->add_option(o);
        }
        return send(player, command);
    }

    /// Hand to battlefield with a client's Command_MoveCard; the events stay in @ref last.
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
        last = std::make_unique<GameEventStorage>();
        EXPECT_EQ(player->processGameCommand(command, commandRc, *last), Response::RespOk);
        return find(player, ZoneNames::TABLE, name);
    }

    static Response::ResponseCode aim(Server_Player *player, Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (auto *card = qobject_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(qobject_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// @p player's spell @p name aimed at @p target and resolved; returns the notice (empty when automated).
    QString cast(Server_Player *player, const QString &name, Server_ArrowTarget *target)
    {
        Server_Card *spell = put(player, name, ZoneNames::STACK);
        EXPECT_EQ(aim(player, spell, target), Response::RespOk);
        GameEventStorage ges;
        (void)resolve(player, spell, ges);
        return noticeText(ges);
    }

    static int countersOf(const Server_Card *card, const char *type)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(type)));
    }

    static int poisonOf(const Server_Player *player)
    {
        const Server_Counter *poison = player->getCounters().value(player->getPoisonCounterId(), nullptr);
        return poison ? poison->getCount() : 0;
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    std::unique_ptr<GameEventStorage> last;
};

// #4262: the raider's lines are about permanents and players; the exiled card is neither.
TEST_F(CounterLineFiltersTest, ALineAboutPermanentsLeavesACounterOnAnExiledCardAlone)
{
    startGame();
    put(players[0], "Test Hitter");
    put(players[2], "Test Raider"); // an opponent of the player who puts the hit counter: it would halve one to none
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_EQ(moveCmd(players[1], bear, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(find(players[1], ZoneNames::EXILE, "Test Bear"), bear);
    EXPECT_EQ(countersOf(bear, "HIT"), 1);
}

TEST_F(CounterLineFiltersTest, TheSameLineStillReadsPermanents)
{
    startGame();
    put(players[0], "Test Raider");
    EXPECT_EQ(countersOf(enter(players[0], "Test Cub"), "P1P1"), 4); // its controller puts them: doubled
    EXPECT_EQ(countersOf(enter(players[1], "Test Cub"), "P1P1"), 1); // an opponent does: halved
}

// #4276: a permanent entering with counters is no modular trigger.
TEST_F(CounterLineFiltersTest, ALineAboutModularTriggersLeavesOtherCountersAlone)
{
    startGame();
    put(players[0], "Test Wasp");
    EXPECT_EQ(countersOf(enter(players[0], "Test Cub"), "P1P1"), 2);
    EXPECT_EQ(countersOf(enter(players[0], "Test Urn"), "CHARGE"), 3);
    EXPECT_EQ(countersOf(enter(players[1], "Test Cub"), "P1P1"), 2);
    Server_Card *bear = put(players[0], "Test Bear");
    EXPECT_EQ(cast(players[0], "Test Grow", bear), QString());
    EXPECT_EQ(countersOf(bear, "P1P1"), 1);
}

TEST_F(CounterLineFiltersTest, AnotherTriggersCountersAreNotModular)
{
    startGame();
    put(players[0], "Test Wasp");
    Server_Card *trainer = enter(players[0], "Test Trainer");
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], offer, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(countersOf(trainer, "P1P1"), 1);
}

TEST_F(CounterLineFiltersTest, AModularTriggersCountersAreLeftToThePlayersWithANotice)
{
    startGame();
    put(players[0], "Test Wasp");
    Server_Card *golem = put(players[0], "Test Golem");
    Server_Card *recombiner = enter(players[0], "Test Recombiner");
    ASSERT_EQ(countersOf(recombiner, "P1P1"), 3);
    ASSERT_EQ(moveCmd(players[0], recombiner, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(aim(players[0], offer, golem), Response::RespOk);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], offer, ges), Response::RespOk);
    EXPECT_TRUE(noticeText(ges).contains(QStringLiteral("Test Wasp"))) << noticeText(ges).toStdString();
    EXPECT_EQ(countersOf(golem, "P1P1"), 0);
}

TEST_F(CounterLineFiltersTest, ALineAboutPoisonYouGetLeavesEverythingElseAlone)
{
    startGame();
    put(players[0], "Test Cure");
    EXPECT_EQ(countersOf(enter(players[0], "Test Cub"), "P1P1"), 2);
    EXPECT_EQ(countersOf(enter(players[1], "Test Cub"), "P1P1"), 2);
    Server_Card *bear = put(players[0], "Test Bear");
    EXPECT_EQ(cast(players[0], "Test Grow", bear), QString());
    EXPECT_EQ(countersOf(bear, "P1P1"), 1);
    EXPECT_EQ(cast(players[0], "Test Venom", players[1]), QString());
    EXPECT_EQ(poisonOf(players[1]), 2);
}

TEST_F(CounterLineFiltersTest, ALineAboutPoisonYouGetStillStopsThatPoison)
{
    startGame();
    put(players[0], "Test Cure");
    EXPECT_TRUE(cast(players[1], "Test Venom", players[0]).contains(QStringLiteral("Test Cure")));
    EXPECT_EQ(poisonOf(players[0]), 0);
}

TEST_F(CounterLineFiltersTest, AnUnreadableBodyRefusesOnlyTheCountersItsFiltersName)
{
    startGame();
    put(players[0], "Test Weird");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    Server_Card *urn = put(players[0], "Test Urn");
    const int charged = countersOf(urn, "CHARGE");
    EXPECT_TRUE(cast(players[0], "Test Grow", bear).contains(QStringLiteral("Test Weird")));
    EXPECT_EQ(countersOf(bear, "P1P1"), 0);
    EXPECT_EQ(cast(players[0], "Test Grow", theirs), QString()); // another player's creature
    EXPECT_EQ(countersOf(theirs, "P1P1"), 1);
    EXPECT_EQ(cast(players[0], "Test Charge", bear), QString()); // another counter type
    EXPECT_EQ(countersOf(bear, "CHARGE"), 1);
    EXPECT_EQ(cast(players[0], "Test Grow", urn), QString()); // not a creature
    EXPECT_EQ(countersOf(urn, "P1P1"), 1);
    EXPECT_EQ(countersOf(urn, "CHARGE"), charged);
}

TEST_F(CounterLineFiltersTest, EnterCountersLeftToThePlayersComeWithANotice)
{
    startGame();
    put(players[0], "Test Weird");
    EXPECT_EQ(countersOf(enter(players[0], "Test Cub"), "P1P1"), 0);
    EXPECT_TRUE(noticeText(*last).contains(QStringLiteral("Test Weird"))) << noticeText(*last).toStdString();
    EXPECT_EQ(countersOf(enter(players[1], "Test Cub"), "P1P1"), 2);
}

} // namespace
