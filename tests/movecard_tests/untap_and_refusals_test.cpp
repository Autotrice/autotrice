/** @file untap_and_refusals_test.cpp
 *  @brief #2694: resolves the shapes of Animist's Awakening (the remembered lands untap when the graveyard count
 *         holds), Shell of the Last Kappa (TargetValidTargeting$ on a move off the stack), the first loop of Killing
 *         Wave (a player with no creatures) and Mishra's War Machine (the discard is paid). Made-up card names.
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
#include <initializer_list>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"zap", "Name:Test Zap\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Player | NumDmg$ 3\n"},
    // Animist's Awakening.
    {"awakening",
     "Name:Test Awakening\nManaCost:X G\nTypes:Sorcery\n"
     "A:SP$ Dig | DigNum$ X | Reveal$ True | ChangeNum$ All | ChangeValid$ Land | DestinationZone$ Battlefield | "
     "Tapped$ True | RememberChanged$ True | RestRandomOrder$ True | SubAbility$ DBUntap\n"
     "SVar:DBUntap:DB$ Untap | Defined$ Remembered | ConditionPresent$ Instant.YouOwn,Sorcery.YouOwn | "
     "ConditionZone$ Graveyard | ConditionCompare$ GE2\n"
     "SVar:X:Count$xPaid\n"},
    // Shell of the Last Kappa, first ability.
    {"shell", "Name:Test Shell\nManaCost:3\nTypes:Legendary Artifact\n"
              "A:AB$ ChangeZone | Cost$ 3 T | Origin$ Stack | Destination$ Exile | TargetValidTargeting$ You | "
              "TgtPrompt$ Choose target instant or sorcery spell that targets you | ValidTgts$ "
              "Card.Instant,Card.Sorcery\n"},
    // Killing Wave's first loop, then its sacrifice. The real card's second loop (the life payment) stays manual.
    {"wave", "Name:Test Wave\nManaCost:B\nTypes:Sorcery\n"
             "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBChooseKeep | SubAbility$ DBSacAll\n"
             "SVar:DBChooseKeep:DB$ ChooseCard | Defined$ Remembered | Choices$ Creature.RememberedPlayerCtrl | "
             "MinAmount$ 0 | Amount$ Count$Valid Creature.RememberedPlayerCtrl | RememberChosen$ True\n"
             "SVar:DBSacAll:DB$ SacrificeAll | ValidCards$ Creature.!IsRemembered | SubAbility$ DBCleanup\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    // Mishra's War Machine, without banding.
    {"machine", "Name:Test Machine\nManaCost:7\nTypes:Artifact Creature Juggernaut\nPT:5/5\n"
                "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ "
                "TrigDealDamage\n"
                "SVar:TrigDealDamage:DB$ DealDamage | Defined$ You | NumDmg$ 3 | UnlessPayer$ You | UnlessCost$ "
                "Discard<1/Card> | RememberDamaged$ True | SubAbility$ DBTap\n"
                "SVar:DBTap:DB$ Tap | ConditionPlayerDefined$ Remembered | ConditionPlayerContains$ You | "
                "SubAbility$ DBCleanup\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Awakening", "Test Shell", "Test Wave", "Test Machine", "Test Zap", "Test Zap",
                             "Test Bear", "Test Bear", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// Why the server left the resolve to the players, or empty.
QString refusalOf(const GameEventStorage &ges)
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

class UntapAndRefusalsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                // The library (a hidden zone) addresses a card by position, the hand by id.
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? index : cards[index]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int countIn(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, QString *refusal = nullptr)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer response(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->cmdResolveCard(cmd, response, ges);
        if (refusal) {
            *refusal = refusalOf(ges);
        }
        return code;
    }

    /// Answers the pending prompt, which must be @p player's, with @p options; returns the refusal, if any.
    QString answer(Server_Player *player, std::initializer_list<unsigned> options)
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            ADD_FAILURE() << "nothing was asked";
            return {};
        }
        EXPECT_EQ(pending->responderId, player->getPlayerId());
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pending->promptId);
        for (const unsigned option : options) {
            cmd.add_option(option);
        }
        ResponseContainer response(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdPromptResponse(cmd, response, ges), Response::RespOk);
        return refusalOf(ges);
    }

    /// Points @p spell (on @p from's stack) at @p to, or at @p card in one of @p to's zones.
    static Response::ResponseCode
    arrow(Server_Player *from, const Server_Card *spell, Server_Player *to, const Server_Card *card = nullptr)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(to->getPlayerId());
        if (card) {
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        }
        ResponseContainer response(0);
        GameEventStorage ges;
        return from->cmdCreateArrow(cmd, response, ges);
    }

    /// Resolves Test Awakening for X = 5 and checks that every land it put down is @p tapped.
    void awaken(bool tapped)
    {
        Server_Card *spell = place(players[0], "Test Awakening", ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        spell->setXPaid(5);
        // The test shuffle leaves the other cards on top of the library, so put three lands there. All three leave it
        // first: place() takes the topmost Forest, which would be the one just put back.
        QList<Server_Card *> forests;
        for (int i = 0; i < 3; ++i) {
            forests.append(place(players[0], "Forest", ZoneNames::HAND));
            ASSERT_NE(forests.last(), nullptr);
        }
        for (const Server_Card *forest : forests) {
            CardToMove move;
            move.set_card_id(forest->getId());
            GameEventStorage ges;
            ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::HAND), {&move},
                                           zone(players[0], ZoneNames::DECK), 0, 0),
                      Response::RespOk);
        }
        int lands = 0;
        const QList<Server_Card *> library = zone(players[0], ZoneNames::DECK)->getCards();
        for (const Server_Card *card : library.mid(0, 5)) {
            lands += card->getName() == QLatin1String("Forest") ? 1 : 0;
        }
        ASSERT_GE(lands, 3);
        QString refusal;
        ASSERT_EQ(resolve(players[0], spell, &refusal), Response::RespOk) << refusal.toStdString();
        ASSERT_EQ(game->getPendingResolve(), nullptr);
        EXPECT_EQ(countIn(players[0], ZoneNames::TABLE, "Forest"), lands);
        for (const Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
            EXPECT_EQ(card->getTapped(), tapped) << card->getName().toStdString();
        }
    }

    /// Puts Test Machine on the battlefield, begins its controller's upkeep and resolves the trigger up to the
    /// "discard a card?" question.
    Server_Card *upkeepWithMachine()
    {
        Server_Card *machine = place(players[0], "Test Machine", ZoneNames::TABLE);
        place(players[0], "Forest", ZoneNames::HAND); // at least two cards, so the discard asks which
        place(players[0], "Forest", ZoneNames::HAND);
        game->setActivePlayer(players[0]->getPlayerId());
        game->setActivePhase(1); // upkeep
        const QList<Server_Card *> offered = offers(players[0]);
        EXPECT_EQ(offered.size(), 1);
        if (!machine || offered.size() != 1) {
            return nullptr;
        }
        QString refusal;
        EXPECT_EQ(resolve(players[0], offered.first(), &refusal), Response::RespOk) << refusal.toStdString();
        return machine;
    }
};

int lifeOf(Server_Player *player)
{
    return player->getCounters().value(0)->getCount();
}

} // namespace

TEST_F(UntapAndRefusalsTest, AwakeningUntapsTheLandsWithTwoSpellsInTheGraveyard)
{
    startGame();
    place(players[0], "Test Zap", ZoneNames::GRAVE);
    place(players[0], "Test Zap", ZoneNames::GRAVE);
    awaken(false);
}

TEST_F(UntapAndRefusalsTest, AwakeningLeavesTheLandsTappedWithoutSpellMastery)
{
    startGame();
    // One of the caster's own, and two that another player owns.
    place(players[0], "Test Zap", ZoneNames::GRAVE);
    place(players[1], "Test Zap", ZoneNames::GRAVE);
    place(players[1], "Test Zap", ZoneNames::GRAVE);
    awaken(true);
}

TEST_F(UntapAndRefusalsTest, ShellExilesASpellThatTargetsItsController)
{
    startGame();
    Server_Card *shell = place(players[0], "Test Shell", ZoneNames::TABLE);
    Server_Card *zap = place(players[1], "Test Zap", ZoneNames::STACK);
    ASSERT_NE(shell, nullptr);
    ASSERT_NE(zap, nullptr);
    ASSERT_EQ(arrow(players[1], zap, players[0]), Response::RespOk);
    Command_ActivateAbility cmd; // the costs are advisory: nothing is paid
    cmd.set_card_id(shell->getId());
    cmd.set_ability_index(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1);
    ASSERT_EQ(arrow(players[0], stack.first(), players[1], zap), Response::RespOk);
    QString refusal;
    ASSERT_EQ(resolve(players[0], stack.first(), &refusal), Response::RespOk) << refusal.toStdString();
    EXPECT_TRUE(refusal.isEmpty()) << refusal.toStdString();
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Zap"), 0);
    EXPECT_EQ(countIn(players[1], ZoneNames::EXILE, "Test Zap"), 1);
    EXPECT_EQ(lifeOf(players[0]), 40);
}

TEST_F(UntapAndRefusalsTest, ShellLeavesASpellThatTargetsSomeoneElse)
{
    startGame();
    Server_Card *shell = place(players[0], "Test Shell", ZoneNames::TABLE);
    Server_Card *zap = place(players[1], "Test Zap", ZoneNames::STACK);
    ASSERT_NE(shell, nullptr);
    ASSERT_NE(zap, nullptr);
    ASSERT_EQ(arrow(players[1], zap, players[2]), Response::RespOk);
    Command_ActivateAbility cmd;
    cmd.set_card_id(shell->getId());
    cmd.set_ability_index(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1);
    arrow(players[0], stack.first(), players[1], zap); // refused here or when it resolves
    resolve(players[0], stack.first());
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Zap"), 1);
    EXPECT_EQ(countIn(players[1], ZoneNames::EXILE, "Test Zap"), 0);
}

TEST_F(UntapAndRefusalsTest, WaveSkipsAPlayerWithNoCreatures)
{
    startGame();
    place(players[0], "Test Bear", ZoneNames::TABLE);
    place(players[0], "Test Bear", ZoneNames::TABLE);
    place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *wave = place(players[0], "Test Wave", ZoneNames::STACK);
    ASSERT_NE(wave, nullptr);
    QString refusal;
    ASSERT_EQ(resolve(players[0], wave, &refusal), Response::RespOk) << refusal.toStdString();
    EXPECT_EQ(answer(players[0], {0}), QString()); // keeps one of two
    EXPECT_EQ(answer(players[2], {0}), QString()); // the player in between has none and isn't asked
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countIn(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(countIn(players[2], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(countIn(players[0], ZoneNames::STACK, "Test Wave"), 0);
}

TEST_F(UntapAndRefusalsTest, MachineDoesNothingMoreWhenItsControllerDiscards)
{
    startGame();
    Server_Card *machine = upkeepWithMachine();
    ASSERT_NE(machine, nullptr);
    const int hand = int(zone(players[0], ZoneNames::HAND)->getCards().size());
    EXPECT_EQ(answer(players[0], {0}), QString()); // pay
    EXPECT_EQ(answer(players[0], {0}), QString()); // the card to discard
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(int(zone(players[0], ZoneNames::HAND)->getCards().size()), hand - 1);
    EXPECT_EQ(lifeOf(players[0]), 40);
    EXPECT_FALSE(machine->getTapped());
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the trigger resolved";
}

TEST_F(UntapAndRefusalsTest, MachineDamagesItsControllerAndTapsWhenTheyDecline)
{
    startGame();
    Server_Card *machine = upkeepWithMachine();
    ASSERT_NE(machine, nullptr);
    const int hand = int(zone(players[0], ZoneNames::HAND)->getCards().size());
    EXPECT_EQ(answer(players[0], {1}), QString()); // decline
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(int(zone(players[0], ZoneNames::HAND)->getCards().size()), hand);
    EXPECT_EQ(lifeOf(players[0]), 37);
    EXPECT_TRUE(machine->getTapped());
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the trigger resolved";
}
