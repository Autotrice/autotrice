/** @file condition_gate_test.cpp
 *  @brief Tests for CONDITION-GATE: the generic ConditionPresent$ / ConditionDefined$ / ConditionCompare$ gate on a
 *         chain link (rules::LinkGate, linkgate::check), measured when the resolver plans the link. The spells are
 *         real Forge scripts (FORGE_CARDSFOLDER; skipped when unset); the permanents are made up.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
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
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kRealScripts[][2] = {
    {"c/choking_sands.txt", "sands"},
    {"p/peppersmoke.txt", "pepper"},
    {"d/dire_tactics.txt", "tactics"},
    {"c/compleat_devotion.txt", "devotion"},
    {"s/strider_ranger_of_the_north.txt", "strider"},
    {"e/eagle_of_deliverance.txt", "eagle"},
    {"f/fallers_faithful.txt", "fallers"},
    {"p/prophesied_end.txt", "prophesied"},
    {"a/auntie_ool_cursewretch.txt", "ool"},
    {"d/dathon_his_heart_open.txt", "dathon"},
    {"t/toph_hardheaded_teacher.txt", "toph"},
    {"d/dermoplasm.txt", "dermoplasm"},
};

const char *kScripts[][2] = {
    {"watcher", "Name:Test Watcher\nManaCost:2\nTypes:Enchantment\n"
                "T:Mode$ CounterAddedOnce | ValidCard$ Creature | CounterType$ M1M1 | TriggerZones$ Battlefield | "
                "Execute$ TrigDraw\n"
                "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1 | ConditionDefined$ TriggeredCardLKICopy | "
                "ConditionPresent$ Card.YouCtrl | SubAbility$ DBLoseLife\n"
                "SVar:DBLoseLife:DB$ LoseLife | LifeAmount$ 1 | Defined$ TriggeredCardController | "
                "ConditionDefined$ TriggeredCardLKICopy | ConditionPresent$ Card.YouDontCtrl\n"},
    {"spellwatcher", "Name:Test Spell Watcher\nManaCost:2\nTypes:Enchantment\n"
                     "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
                     "Execute$ TrigLife\n"
                     "SVar:TrigLife:DB$ GainLife | Defined$ You | LifeAmount$ 2 | ConditionDefined$ TriggeredCard | "
                     "ConditionPresent$ Card.Creature\n"},
    {"steal", "Name:Test Steal\nManaCost:3 U\nTypes:Sorcery\nA:SP$ GainControl | ValidTgts$ Creature\n"},
    {"shrinker", "Name:Test Shrinker\nManaCost:2\nTypes:Creature Imp\nPT:3/3\n"
                 "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ M1M1 | CounterNum$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"faerie", "Name:Test Faerie\nManaCost:1 U\nTypes:Creature Faerie\nPT:1/1\n"},
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    {"waste", "Name:Test Waste\nTypes:Land\n"},
    {"human", "Name:Test Human\nManaCost:W\nTypes:Creature Human\nPT:1/3\n"},
    // The Dire Tactics form: exile, then "if you don't control a Human" lose life equal to its toughness.
    {"tactics2", "Name:Test Tactics\nManaCost:W B\nTypes:Instant\n"
                 "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | "
                 "SubAbility$ DBLose\n"
                 "SVar:DBLose:DB$ LoseLife | ConditionPresent$ Human.YouCtrl | ConditionCompare$ EQ0 | "
                 "Defined$ You | LifeAmount$ X\nSVar:X:Targeted$CardToughness\n"},
    {"growth", "Name:Test Growth\nManaCost:G\nTypes:Instant\n"
               "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +1 | NumDef$ +3\n"},
    // The Strider form: a pump, then a condition on the target as it is after the pump.
    {"surge", "Name:Test Surge\nManaCost:G\nTypes:Instant\n"
              "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +1 | NumDef$ +1 | SubAbility$ DBDraw\n"
              "SVar:DBDraw:DB$ Draw | ConditionDefined$ Targeted | ConditionPresent$ Creature.powerGE3\n"},
    // The Compleat Devotion form: the pump grants the keyword the condition asks for.
    {"wings", "Name:Test Wings\nManaCost:G\nTypes:Instant\n"
              "A:SP$ Pump | ValidTgts$ Creature | KW$ Flying | SubAbility$ DBDraw\n"
              "SVar:DBDraw:DB$ Draw | ConditionDefined$ Targeted | ConditionPresent$ Card.withFlying\n"},
    // The Eagle of Deliverance form: a counter, then a condition on the target's power.
    {"mark", "Name:Test Mark\nManaCost:W\nTypes:Instant\n"
             "A:SP$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1 | SubAbility$ DBDraw\n"
             "SVar:DBDraw:DB$ Draw | ConditionDefined$ Targeted | ConditionPresent$ Creature.powerLE2\n"},
    // A bounce, then a condition on the target that has left: last-known information.
    {"bounce", "Name:Test Bounce\nManaCost:U\nTypes:Instant\n"
               "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Hand | "
               "SubAbility$ DBDraw\n"
               "SVar:DBDraw:DB$ Draw | ConditionDefined$ Targeted | ConditionPresent$ Creature.powerLE1\n"},
    // H8, the Wings of the Cosmos form: "untap it" names the target and gates nothing.
    {"rouse", "Name:Test Rouse\nManaCost:G\nTypes:Instant\n"
              "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +1 | NumDef$ +1 | SubAbility$ DBUntap\n"
              "SVar:DBUntap:DB$ Untap | Defined$ Targeted | ConditionDefined$ Targeted\n"},
    // H8, the Shackle Slinger form: a tap that runs only when the target is untapped.
    {"chill",
     "Name:Test Chill\nManaCost:U\nTypes:Instant\n"
     "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +1 | SubAbility$ DBTap\n"
     "SVar:DBTap:DB$ Tap | Defined$ Targeted | ConditionDefined$ Targeted | ConditionPresent$ Creature.untapped\n"},
    // H8, the Helldozer form: untap only if the destroyed land was nonbasic (the condition reads the target's types).
    {"dozer", "Name:Test Dozer\nManaCost:B\nTypes:Creature Imp\nPT:1/1\n"
              "A:AB$ Destroy | Cost$ T | ValidTgts$ Land | SubAbility$ DBUntap\n"
              "SVar:DBUntap:DB$ Untap | Defined$ Self | ConditionDefined$ Targeted | ConditionPresent$ Land.nonBasic | "
              "ConditionCompare$ EQ1\n"},
    // H8, the Animist's Awakening form: a count of your own instants and sorceries in your graveyard.
    {"recall", "Name:Test Recall\nManaCost:1 U\nTypes:Sorcery\n"
               "A:SP$ Draw | Defined$ You | NumCards$ 1 | ConditionPresent$ Instant.YouOwn,Sorcery.YouOwn | "
               "ConditionZone$ Graveyard | ConditionCompare$ GE2\n"},
    // H8, the Kes form: a counter, a draw, then a sacrifice once the counter count reaches two.
    {"timer", "Name:Test Timer\nManaCost:2\nTypes:Creature Imp\nPT:1/1\n"
              "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ TIME | CounterNum$ 1 | SubAbility$ DBDraw\n"
              "SVar:DBDraw:DB$ Draw | NumCards$ 1 | SubAbility$ DBSac\n"
              "SVar:DBSac:DB$ Sacrifice | SacValid$ Self | ConditionDefined$ Self | "
              "ConditionPresent$ Card.counters_GE2_TIME\n"},
    // H8, the Weatherlight Compleated form: a counter, then two links gated on opposite counter counts.
    {"phyr", "Name:Test Phyr\nManaCost:2\nTypes:Creature Imp\nPT:1/1\n"
             "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ PHYRESIS | CounterNum$ 1 | "
             "SubAbility$ DBDraw\n"
             "SVar:DBDraw:DB$ Draw | ConditionDefined$ Self | ConditionPresent$ Card.Self+counters_GE2_PHYRESIS | "
             "SubAbility$ DBGain\n"
             "SVar:DBGain:DB$ GainLife | LifeAmount$ 3 | ConditionDefined$ Self | "
             "ConditionPresent$ Card.Self+counters_LE1_PHYRESIS\n"},
    // H8: a count of the other spells on the stack; the resolving spell does not count itself.
    {"rider", "Name:Test Rider\nManaCost:1 U\nTypes:Sorcery\n"
              "A:SP$ GainLife | Defined$ You | LifeAmount$ 2 | ConditionPresent$ Card | ConditionZone$ Stack\n"},
    // #1974: IsPresent$ on a spell line is the cast restriction, not a resolve gate: a creature that leaves after the
    // cast doesn't stop the effect.
    {"feast", "Name:Test Feast\nManaCost:B\nTypes:Sorcery\n"
              "A:SP$ GainLife | Defined$ You | LifeAmount$ 2 | IsPresent$ Creature.YouCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Choking Sands", "Peppersmoke", "Peppersmoke", "Dire Tactics", "Compleat Devotion",
          "Strider, Ranger of the North", "Eagle of Deliverance", "Faller's Faithful", "Prophesied End"}) {
        deck.addCard(name, "main");
    }
    for (const char *name :
         {"Test Tactics", "Test Growth", "Test Surge", "Test Wings", "Test Mark", "Test Bounce", "Test Human",
          "Test Rouse", "Test Chill", "Test Watcher", "Test Shrinker", "Test Steal", "Test Spell Watcher", "Test Dozer",
          "Test Recall", "Test Rider", "Test Timer", "Test Phyr", "Test Feast"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        for (const char *name : {"Test Bear", "Test Faerie", "Test Forest", "Test Waste"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ConditionGateTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (const auto &[file, key] : kRealScripts) {
            const QString text = realScript(file);
            if (!text.isEmpty()) {
                server.library.addScript(key, text);
            }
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

    void startGame()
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
                          .commanderRules = false,
                          .automateCardEffects = true};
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Activates the shrinker's ability and resolves it: one -1/-1 counter lands on it, and the watcher's trigger is
    /// offered.
    void shrink(Server_Player *player, Server_Card *shrinker)
    {
        ResponseContainer rc(0);
        GameCommand activate;
        auto *cmd = activate.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(shrinker->getId());
        cmd->set_ability_index(0);
        GameEventStorage activated;
        ASSERT_EQ(player->processGameCommand(activate, rc, activated), Response::RespOk);
        activated.sendToGame(game);
        Server_Card *ability = player->getZones().value(ZoneNames::STACK)->getCards().last();
        GameCommand resolveCommand;
        resolveCommand.MutableExtension(Command_ResolveCard::ext)->set_card_id(ability->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(resolveCommand, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    /// The watcher's offered trigger, on its controller's stack.
    Server_Card *triggerOffer(Server_Player *watcher)
    {
        for (Server_Card *card : watcher->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && !card->isOfferedAbility()) {
                return card;
            }
        }
        return nullptr;
    }

    /// Casts @p card from hand the way a client does (a move to the stack).
    void cast(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    /// Sends the permanent to its holder's graveyard the way a client does, as the -1/-1 counters would have.
    void bury(Server_Card *card)
    {
        auto *holder = qobject_cast<Server_Player *>(card->getZone()->getPlayer());
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(holder->getPlayerId());
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(holder->getPlayerId());
        cmd->set_target_zone(ZoneNames::GRAVE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(holder->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    static int handSize(Server_Player *player)
    {
        return player->getZones().value(ZoneNames::HAND)->getCards().size();
    }
};

#define NEED_SCRIPTS()                                                                                                 \
    if (realScript("c/choking_sands.txt").isEmpty()) {                                                                 \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

QStringList reasonsOf(const rules::CardScriptLibrary &library, const char *name)
{
    QStringList all;
    const auto found = library.find(QString::fromLatin1(name));
    for (const rules::CardFace &face : found.script->faces) {
        for (const auto &ability : rules::checkSupport(face).abilities) {
            all += ability.reasons;
        }
    }
    return all;
}

TEST_F(ConditionGateTest, TheGatedRealScriptsAreAutomatedAndABoardCountBehindAMoveIsNot)
{
    NEED_SCRIPTS();
    EXPECT_TRUE(reasonsOf(server.library, "Choking Sands").isEmpty())
        << reasonsOf(server.library, "Choking Sands").join(' ').toStdString();
    EXPECT_TRUE(reasonsOf(server.library, "Peppersmoke").isEmpty())
        << reasonsOf(server.library, "Peppersmoke").join(' ').toStdString();
    // Exile first, then "if you don't control a Human": the condition is read when its step runs (PR 1082).
    EXPECT_TRUE(reasonsOf(server.library, "Dire Tactics").isEmpty())
        << reasonsOf(server.library, "Dire Tactics").join(' ').toStdString();
    // A condition on the still-present target after a pump or a counter is measured at its step.
    for (const char *name : {"Compleat Devotion", "Strider, Ranger of the North", "Eagle of Deliverance"}) {
        EXPECT_TRUE(reasonsOf(server.library, name).isEmpty())
            << name << ": " << reasonsOf(server.library, name).join(' ').toStdString();
    }
    // A condition on a creature destroyed first (was it dealt damage, was it attacking) is still the players'.
    for (const char *name : {"Faller's Faithful", "Prophesied End"}) {
        EXPECT_FALSE(reasonsOf(server.library, name).isEmpty()) << name;
    }
}

TEST_F(ConditionGateTest, ChokingSandsOnANonbasicLandDealsTheDamageAndUndoes)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *waste = put(players[1], "Test Waste", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Choking Sands", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, waste), Response::RespOk);
    const int before = life(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Waste"), 0);
    EXPECT_EQ(life(players[1]), before - 2) << "the land was nonbasic";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Waste"), 1);
    EXPECT_EQ(life(players[1]), before);
}

TEST_F(ConditionGateTest, ChokingSandsOnABasicLandSkipsTheDamage)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *forest = put(players[1], "Test Forest", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Choking Sands", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, forest), Response::RespOk);
    const int before = life(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Forest"), 0);
    EXPECT_EQ(life(players[1]), before);
}

TEST_F(ConditionGateTest, PeppersmokeDrawsOnlyWithAFaerie)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Peppersmoke", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(handSize(players[0]), hand) << "no Faerie: no card";

    put(players[0], "Test Faerie", ZoneNames::TABLE);
    put(players[2], "Test Faerie", ZoneNames::TABLE); // an opponent's Faerie alone would not count
    Server_Card *second = put(players[0], "Peppersmoke", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], second, bear), Response::RespOk);
    hand = handSize(players[0]);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], second, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(handSize(players[0]), hand + 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
}

TEST_F(ConditionGateTest, PeppersmokeIgnoresAnOpponentsFaerie)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Faerie", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Peppersmoke", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(handSize(players[0]), hand);
}

// CR 608.2h: a card that left the battlefield is read as it last existed there; a pump that applied first counts.
TEST_F(ConditionGateTest, ExileThenNoHumanLosesLifeEqualToTheToughnessAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Tactics", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(life(players[0]), before - 2) << "no Human: lose the exiled bear's toughness";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(life(players[0]), before);
}

TEST_F(ConditionGateTest, ExileThenAnotherHumanLosesNothing)
{
    startGame();
    put(players[0], "Test Human", ZoneNames::TABLE);
    put(players[1], "Test Human", ZoneNames::TABLE); // an opponent's Human does not count
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Tactics", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(life(players[0]), before);
}

TEST_F(ConditionGateTest, ExilingYourOnlyHumanCountsTheHumanAsGone)
{
    startGame();
    Server_Card *human = put(players[0], "Test Human", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Tactics", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, human), Response::RespOk);
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Human"), 1);
    EXPECT_EQ(life(players[0]), before - 3) << "the Human is exiled first, so none is controlled";
}

// The gate delays the amount until the target is in exile, so it needs the facts the target had as it left (CR 608.2h),
// pumps included, not the printed ones.
TEST_F(ConditionGateTest, ExileLosesLifeEqualToAPumpedToughness)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *growth = put(players[1], "Test Growth", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[1], growth, bear), Response::RespOk);
    GameEventStorage g0;
    ASSERT_EQ(resolve(players[1], growth, g0), Response::RespOk) << refusalOf(g0).toStdString();
    Server_Card *spell = put(players[0], "Test Tactics", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(life(players[0]), before - 5) << "the toughness it last had on the battlefield";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), before);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(ConditionGateTest, ATargetConditionAfterAPumpIsMeasuredAfterThePump)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE); // 2/2: 3 power after the +1/+1
    Server_Card *spell = put(players[0], "Test Surge", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(handSize(players[0]), hand + 1) << "power 3 only once the pump applied";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
}

TEST_F(ConditionGateTest, ATargetConditionAfterAPumpThatFallsShortDrawsNothing)
{
    startGame();
    Server_Card *faerie = put(players[1], "Test Faerie", ZoneNames::TABLE); // 1/1: 2 power, below the bar
    Server_Card *second = put(players[0], "Test Surge", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], second, faerie), Response::RespOk);
    const int hand2 = handSize(players[0]);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], second, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(handSize(players[0]), hand2);
}

TEST_F(ConditionGateTest, ATargetConditionOnAKeywordThePumpGrantsIsMeasuredAfterThePump)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE); // no flying until the pump
    Server_Card *spell = put(players[0], "Test Wings", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(handSize(players[0]), hand + 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
}

TEST_F(ConditionGateTest, ATargetConditionAfterACounterIsMeasuredAfterTheCounter)
{
    startGame();
    Server_Card *faerie = put(players[1], "Test Faerie", ZoneNames::TABLE); // 1/1: 2 power after the counter
    Server_Card *spell = put(players[0], "Test Mark", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, faerie), Response::RespOk);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(handSize(players[0]), hand + 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
}

TEST_F(ConditionGateTest, ATargetConditionAfterACounterThatOvershootsDrawsNothing)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE); // 2/2: 3 power, above the bar
    Server_Card *second = put(players[0], "Test Mark", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], second, bear), Response::RespOk);
    const int hand2 = handSize(players[0]);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], second, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(handSize(players[0]), hand2);
}

// The step-time guard would read the bounced creature in its owner's hand, not as it last was on the battlefield
// (CR 608.2h), so this form is refused with a coverage reason and nothing changes.
TEST_F(ConditionGateTest, ATargetConditionAfterABounceStaysManualAndChangesNothing)
{
    const auto found = server.library.find(QStringLiteral("Test Bounce"));
    ASSERT_NE(found.script, nullptr);
    QStringList reasons;
    for (const rules::CardFace &face : found.script->faces) {
        for (const auto &ability : rules::checkSupport(face).abilities) {
            reasons += ability.reasons;
        }
    }
    EXPECT_TRUE(reasons.contains("condition:after-changezone")) << reasons.join(' ').toStdString();

    startGame();
    Server_Card *faerie = put(players[1], "Test Faerie", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Bounce", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, faerie), Response::RespOk);
    const int hand = handSize(players[0]);
    const int theirs = handSize(players[1]);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Faerie"), 1);
    EXPECT_EQ(handSize(players[1]), theirs);
    EXPECT_EQ(handSize(players[0]), hand);
}

TEST_F(ConditionGateTest, UntapGatedOnTheTargetAloneUntapsAfterThePumpAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    bear->setTapped(true);
    Server_Card *spell = put(players[0], "Test Rouse", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_FALSE(bear->getTapped());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(bear->getTapped());
}

TEST_F(ConditionGateTest, TapGatedOnTheTargetBeingUntappedTapsIt)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Chill", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(bear->getTapped());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(bear->getTapped());
}

TEST_F(ConditionGateTest, TapGatedOnTheTargetBeingUntappedLeavesATappedTargetAlone)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    bear->setTapped(true);
    Server_Card *spell = put(players[0], "Test Chill", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(bear->getTapped());
}

TEST_F(ConditionGateTest, UntapAndTapLinksNoLongerRefuseTheConditionKeys)
{
    for (const char *name : {"Test Rouse", "Test Chill", "Test Dozer"}) {
        const QStringList reasons = reasonsOf(server.library, name);
        for (const QString &reason : reasons) {
            EXPECT_FALSE(reason.contains(".Condition")) << name << ": " << reason.toStdString();
        }
    }
}

// H8, Auntie Ool: a counter-put trigger judges the creature it was about with the controller it last had, even when
// the counters killed it. The watcher is made up; the shrinker puts a -1/-1 counter on itself.
TEST_F(ConditionGateTest, AuntieOoolFormIsAutomated)
{
    NEED_SCRIPTS();
    EXPECT_TRUE(reasonsOf(server.library, "Auntie Ool, Cursewretch").isEmpty());
    for (const char *name : {"Dathon, His Heart Open", "Toph, Hardheaded Teacher"}) {
        for (const QString &reason : reasonsOf(server.library, name)) {
            EXPECT_FALSE(reason.contains("ConditionDefined")) << name << ": " << reason.toStdString();
        }
    }
    EXPECT_TRUE(reasonsOf(server.library, "Test Watcher").isEmpty());
    EXPECT_TRUE(reasonsOf(server.library, "Test Spell Watcher").isEmpty());
    EXPECT_TRUE(reasonsOf(server.library, "Test Dozer").isEmpty()) << "Dozer's gate no longer refuses";
}

TEST_F(ConditionGateTest, ACastCreatureSpellIsJudgedByTheTriggeredCardAndUndoes)
{
    startGame();
    put(players[0], "Test Spell Watcher", ZoneNames::TABLE);
    cast(players[0], put(players[0], "Test Bear", ZoneNames::HAND));
    Server_Card *offer = triggerOffer(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), 42);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
}

TEST_F(ConditionGateTest, ACastNonCreatureSpellGainsNothing)
{
    startGame();
    put(players[0], "Test Spell Watcher", ZoneNames::TABLE);
    cast(players[0], put(players[0], "Test Rouse", ZoneNames::HAND));
    Server_Card *offer = triggerOffer(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), 40);
}

TEST_F(ConditionGateTest, ACounterOnYourCreatureDrawsAndUndoes)
{
    startGame();
    put(players[0], "Test Watcher", ZoneNames::TABLE);
    Server_Card *shrinker = put(players[0], "Test Shrinker", ZoneNames::TABLE);
    const int hand = handSize(players[0]);
    shrink(players[0], shrinker);
    Server_Card *offer = triggerOffer(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(handSize(players[0]), hand + 1);
    EXPECT_EQ(life(players[0]), 40);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
}

TEST_F(ConditionGateTest, ACounterOnAnOpponentsCreatureCostsItsControllerALife)
{
    startGame();
    put(players[0], "Test Watcher", ZoneNames::TABLE);
    Server_Card *shrinker = put(players[1], "Test Shrinker", ZoneNames::TABLE);
    const int hand = handSize(players[0]);
    shrink(players[1], shrinker);
    Server_Card *offer = triggerOffer(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(life(players[1]), 39);
    EXPECT_EQ(life(players[0]), 40);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(ConditionGateTest, ACounterThatKilledAStolenCreatureStillDrawsForItsController)
{
    startGame();
    put(players[0], "Test Watcher", ZoneNames::TABLE);
    // Stolen from B by A, then dead before the trigger resolves: the gate still reads it as A's.
    Server_Card *shrinker = put(players[1], "Test Shrinker", ZoneNames::TABLE);
    Server_Card *steal = put(players[0], "Test Steal", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], steal, shrinker), Response::RespOk);
    GameEventStorage stolen;
    ASSERT_EQ(resolve(players[0], steal, stolen), Response::RespOk) << refusalOf(stolen).toStdString();
    ASSERT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 2);
    Server_Card *mine = players[0]->getZones().value(ZoneNames::TABLE)->getCards().last();
    ASSERT_EQ(mine->getName(), QString("Test Shrinker"));
    const int hand = handSize(players[0]);
    shrink(players[0], mine);
    Server_Card *offer = triggerOffer(players[0]);
    ASSERT_NE(offer, nullptr);
    bury(mine);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(handSize(players[0]), hand + 1) << "A controlled it when the counter went on";
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(ConditionGateTest, ACounterThatKilledAnOpponentsCreatureStillCostsItsControllerALife)
{
    startGame();
    put(players[0], "Test Watcher", ZoneNames::TABLE);
    Server_Card *shrinker = put(players[1], "Test Shrinker", ZoneNames::TABLE);
    const int hand = handSize(players[0]);
    shrink(players[1], shrinker);
    Server_Card *offer = triggerOffer(players[0]);
    ASSERT_NE(offer, nullptr);
    bury(shrinker);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(life(players[1]), 39);
}

} // namespace

TEST_F(ConditionGateTest, AGraveyardCountOfYourOwnSpellsGatesTheDrawAndUndoes)
{
    startGame();
    for (const char *name : {"Test Recall", "Test Rider"}) {
        EXPECT_TRUE(reasonsOf(server.library, name).isEmpty())
            << name << ": " << reasonsOf(server.library, name).join(' ').toStdString();
    }
    put(players[0], "Test Growth", ZoneNames::GRAVE);
    put(players[0], "Test Tactics", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Recall", ZoneNames::STACK);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(handSize(players[0]), hand + 1) << "two instants in the graveyard";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
}

TEST_F(ConditionGateTest, AGraveyardCountBelowTheCompareDrawsNothing)
{
    startGame();
    put(players[0], "Test Growth", ZoneNames::GRAVE);
    put(players[0], "Test Bear", ZoneNames::GRAVE);   // not an instant or sorcery
    put(players[1], "Test Growth", ZoneNames::GRAVE); // an opponent's does not count as yours
    Server_Card *spell = put(players[0], "Test Recall", ZoneNames::STACK);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Recall"), 1) << "the spell itself still resolved";
}

TEST_F(ConditionGateTest, TheResolvingSpellDoesNotCountItselfOnTheStack)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Rider", ZoneNames::STACK);
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), before) << "nothing else is on the stack";

    put(players[1], "Test Bear", ZoneNames::STACK);
    Server_Card *second = put(players[0], "Test Rider", ZoneNames::STACK);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], second, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(life(players[0]), before + 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), before);
}

// #1974: IsPresent$ on a spell line is Forge's "Cast this spell only if ..." restriction, judged when the spell is
// cast. The resolving spell must not judge it again: a creature that left in response doesn't skip the effect.
TEST_F(ConditionGateTest, ASpellCastRestrictionIsNotJudgedAgainAtResolve)
{
    startGame();
    EXPECT_TRUE(reasonsOf(server.library, "Test Feast").isEmpty())
        << reasonsOf(server.library, "Test Feast").join(' ').toStdString();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = put(players[0], "Test Feast", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    bury(bear); // the condition that allowed the cast no longer holds
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), before + 2);
}

TEST_F(ConditionGateTest, ACounterThenLinksGatedOnTheCounterCountAreAutomated)
{
    EXPECT_TRUE(reasonsOf(server.library, "Test Phyr").isEmpty())
        << reasonsOf(server.library, "Test Phyr").join(' ').toStdString();
    // P6a: a sacrifice gated on the counter count is guarded too (the test below resolves it).
    EXPECT_TRUE(reasonsOf(server.library, "Test Timer").isEmpty())
        << reasonsOf(server.library, "Test Timer").join(' ').toStdString();
}

TEST_F(ConditionGateTest, TheCounterCountPicksWhichGatedLinkRunsAndUndoes)
{
    startGame();
    Server_Card *phyr = put(players[0], "Test Phyr", ZoneNames::TABLE);
    const int hand = handSize(players[0]);
    const int before = life(players[0]);
    shrink(players[0], phyr); // one counter: the life gain runs, the draw does not
    EXPECT_EQ(life(players[0]), before + 3);
    EXPECT_EQ(handSize(players[0]), hand);
    shrink(players[0], phyr); // two counters: the draw runs, the life gain does not
    EXPECT_EQ(life(players[0]), before + 3);
    EXPECT_EQ(handSize(players[0]), hand + 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
}

// P6a: Dermoplasm cheats a creature from hand onto the battlefield, then bounces itself back "if a creature was put
// there": the remembered cards are on the battlefield where the gate reads them, whatever zone they came from.
TEST_F(ConditionGateTest, DermoplasmsRememberedGateAfterAHandCheatIsAutomated)
{
    NEED_SCRIPTS();
    EXPECT_TRUE(reasonsOf(server.library, "Dermoplasm").isEmpty())
        << reasonsOf(server.library, "Dermoplasm").join(' ').toStdString();
}

// P6a: the sacrifice asks nobody, so its gate is read when the step is reached: false with one counter, true with two.
TEST_F(ConditionGateTest, ASacrificeGatedOnTheCounterCountWaitsForTheStepAndUndoes)
{
    startGame();
    Server_Card *timer = put(players[0], "Test Timer", ZoneNames::TABLE);
    shrink(players[0], timer); // one TIME counter: the gate is false, nothing is sacrificed
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Timer"), 1);
    shrink(players[0], timer); // two counters: the gate holds when the sacrifice is reached
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Timer"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Timer"), 1);
}
