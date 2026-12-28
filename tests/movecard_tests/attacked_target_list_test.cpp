/** @file attacked_target_list_test.cpp
 *  @brief ATTACKED-TARGET-LIST: AttackedTarget$ limits the declaration's attacker lists and counts
 *         (TriggeredAttackers, TriggerObjectsAttackers$, ValidAttackersAmount$) and a trigger-doubler copy
 *         keeps the named attackers. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QMap>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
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
    // Sabotage Strategist: only the creatures attacking the watcher's controller get -1/-0.
    {"strategist", "Name:Test Strategist\nManaCost:1 U\nTypes:Creature Human\nPT:1/1\n"
                   "T:Mode$ AttackersDeclared | AttackedTarget$ You | TriggerZones$ Battlefield | Execute$ TrigCurse\n"
                   "SVar:TrigCurse:DB$ Pump | Defined$ TriggeredAttackers | NumAtt$ -1 | IsCurse$ True\n"},
    // ValidAttackersAmount$ counts only the attackers whose target passes AttackedTarget$.
    {"declared_count",
     "Name:Test Declared Count\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ AttackersDeclared | AttackedTarget$ You | ValidAttackersAmount$ EQ1 | TriggerZones$ Battlefield | "
     "Execute$ TrigGain\n"
     "SVar:TrigGain:DB$ GainLife | LifeAmount$ X\nSVar:X:TriggerObjectsAttackers$Amount\n"},
    // TriggerObjectsAttackers$Valid reads only the attackers whose target passes AttackedTarget$.
    {"declared_valid",
     "Name:Test Declared Valid\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ AttackersDeclared | AttackedTarget$ You | TriggerZones$ Battlefield | Execute$ TrigGain\n"
     "SVar:TrigGain:DB$ GainLife | LifeAmount$ X\nSVar:X:TriggerObjectsAttackers$Valid Creature\n"},
    // Each declared attacker is classified by what it attacks, not only the event's own attacker.
    {"walker_count",
     "Name:Test Walker Count\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ AttackersDeclared | AttackedTarget$ Planeswalker.YouCtrl | ValidAttackersAmount$ EQ1 | TriggerZones$ "
     "Battlefield | Execute$ TrigGain\n"
     "SVar:TrigGain:DB$ GainLife | LifeAmount$ X\nSVar:X:TriggerObjectsAttackers$Amount\n"},
    // Every matched attacker gets +1/+1; a doubler copy must name the same attackers.
    {"captain", "Name:Test Captain\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\n"
                "T:Mode$ AttackersDeclared | ValidAttackers$ Creature.YouCtrl | TriggerZones$ Battlefield | "
                "Execute$ TrigPump\n"
                "SVar:TrigPump:DB$ Pump | Defined$ TriggeredAttackers | NumAtt$ +1\n"},
    {"doubler", "Name:Test Doubler\nManaCost:4\nTypes:Artifact\n"
                "S:Mode$ Panharmonicon | ValidMode$ AttackersDeclared | ValidCard$ Creature.YouCtrl | ValidCause$ "
                "Creature | Description$ doubles attack triggers\n"},
    // Only a Bear cause doubles: a Bear attacking someone else must not double a Goblin's trigger.
    {"bear_doubler",
     "Name:Test Bear Doubler\nManaCost:4\nTypes:Artifact\n"
     "S:Mode$ Panharmonicon | ValidMode$ AttackersDeclared | ValidCard$ Permanent.YouCtrl | ValidCause$ "
     "Bear | Description$ doubles Bear-caused attack triggers\n"},
    {"attacker", "Name:Test Attacker\nManaCost:1 R\nTypes:Creature Goblin\nPT:3/3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"walker", "Name:Test Walker\nManaCost:2 U\nTypes:Planeswalker Jace\nLoyalty:3\n"},
    // Witch-king, Sky Scourge: sum only the attacking Wraiths' power (TriggerObjectsAttackers$CardPower).
    {"wraith_king",
     "Name:Test Wraith King\nManaCost:3 B R\nTypes:Creature Wraith Noble\nPT:5/5\n"
     "T:Mode$ AttackersDeclared | ValidAttackers$ Wraith.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigExile\n"
     "SVar:TrigExile:DB$ Dig | DigNum$ X | ChangeNum$ All | DestinationZone$ Exile\n"
     "SVar:X:TriggerObjectsAttackers$CardPower\n"},
    {"brute", "Name:Test Brute\nManaCost:3 G\nTypes:Creature Beast\nPT:4/4\n"},
    // Aloy, Savior of Meridian: discover the greatest power among attacking artifact creatures.
    {"aloy",
     "Name:Test Aloy\nManaCost:3 G U\nTypes:Creature Human\nPT:2/3\n"
     "T:Mode$ AttackersDeclared | ValidAttackers$ Artifact.Creature.YouCtrl | TriggerZones$ Battlefield | "
     "Execute$ TrigDiscover\n"
     "SVar:TrigDiscover:DB$ Discover | Num$ X\n"
     "SVar:X:TriggerObjectsAttackers$GreatestCardPower\n"},
    {"artifact_bear", "Name:Test Artifact Bear\nManaCost:2\nTypes:Artifact Creature Construct\nPT:2/2\n"},
    {"giant", "Name:Test Giant\nManaCost:4 R R\nTypes:Creature Giant\nPT:6/6\n"},
    // TriggerObjectsAttackers$Valid still reads the full declaration list, not only ValidAttackers$ matches.
    {"wraith_valid",
     "Name:Test Wraith Valid\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ AttackersDeclared | ValidAttackers$ Wraith.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigGain\n"
     "SVar:TrigGain:DB$ GainLife | LifeAmount$ X\n"
     "SVar:X:TriggerObjectsAttackers$Valid Bear\n"},
    {"wraith_attacker", "Name:Test Wraith\nManaCost:3 B\nTypes:Creature Wraith\nPT:5/5\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Strategist", "Test Declared Count", "Test Declared Valid", "Test Walker Count", "Test Captain",
          "Test Doubler", "Test Bear Doubler", "Test Attacker", "Test Bear", "Test Walker", "Test Wraith King",
          "Test Brute", "Test Aloy", "Test Artifact Bear", "Test Giant", "Test Wraith Valid", "Test Wraith"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    deck.addCard("Test Brute", "main");
    deck.addCard("Test Artifact Bear", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AttackedTargetListTest : public ::testing::Test
{
protected:
    QuietRng testRng;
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

    /// Moves the first card called @p name from the library or hand to @p to (a zone name) outside any command.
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
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        // The server only knows P/T from the client's card database; tests set it.
                        static const QMap<QString, QString> pts = {
                            {"Test Bear", "2/2"}, {"Test Attacker", "3/3"}, {"Test Strategist", "1/1"}};
                        if (pts.contains(name)) {
                            card->setPT(pts.value(name));
                        }
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode resolveCmd(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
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

    static constexpr int kDeclareAttackers = 5;

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender, int defenderCard = -1)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(defenderCard);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirm(Server_Player *player, Command_ConfirmCombat::Step step)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(step);
        cmd.set_unconfirm(false);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    int powerOf(const Server_Card *card) const
    {
        return serverrules::factsOf(server.library, card, true).power;
    }

    int lifeOf(const Server_Player *player) const
    {
        return player->getLifeTotal();
    }
};

// Sabotage Strategist names only the creatures attacking its controller, not another attacked player.
TEST_F(AttackedTargetListTest, AttackedTargetYouLimitsTriggeredAttackers)
{
    startGame();
    place(players[1], "Test Strategist", ZoneNames::TABLE);
    Server_Card *goblin = place(players[0], "Test Attacker", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], goblin, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], bear, players[2]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    ASSERT_EQ(offers(players[1]).size(), 1);
    ASSERT_EQ(resolveCmd(players[1], offers(players[1]).first()), Response::RespOk);
    EXPECT_EQ(powerOf(goblin), 2) << "attacks the Strategist's controller";
    EXPECT_EQ(powerOf(bear), 2) << "attacks someone else";
}

// ValidAttackersAmount$ and TriggerObjectsAttackers$Amount count only the attackers at the accepted target.
TEST_F(AttackedTargetListTest, AttackedTargetYouLimitsTheAttackerAmount)
{
    startGame();
    place(players[1], "Test Declared Count", ZoneNames::TABLE);
    Server_Card *goblin = place(players[0], "Test Attacker", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], goblin, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], bear, players[2]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    const int life = lifeOf(players[1]);
    ASSERT_EQ(offers(players[1]).size(), 1) << "one attacker attacks player 1, so EQ1 holds";
    ASSERT_EQ(resolveCmd(players[1], offers(players[1]).first()), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), life + 1) << "the amount is the one attacker at the accepted target";
}

// Two attackers at the same player: the count is 2, so EQ1 does not hold.
TEST_F(AttackedTargetListTest, AttackedTargetYouDoesNotCountOtherTargets)
{
    startGame();
    place(players[1], "Test Declared Count", ZoneNames::TABLE);
    Server_Card *goblin = place(players[0], "Test Attacker", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], goblin, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], bear, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    EXPECT_TRUE(offers(players[1]).isEmpty()) << "two attackers attack player 1";
}

// TriggerObjectsAttackers$Valid reads only the attackers at the accepted target.
TEST_F(AttackedTargetListTest, AttackedTargetYouLimitsTriggerObjectsAttackersValid)
{
    startGame();
    place(players[1], "Test Declared Valid", ZoneNames::TABLE);
    Server_Card *goblin = place(players[0], "Test Attacker", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], goblin, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], bear, players[2]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    const int life = lifeOf(players[1]);
    ASSERT_EQ(offers(players[1]).size(), 1);
    ASSERT_EQ(resolveCmd(players[1], offers(players[1]).first()), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), life + 1) << "only the attacker at player 1 is named";
}

// Each declared attacker carries what it attacks: a planeswalker at the watcher's player counts, another player
// does not.
TEST_F(AttackedTargetListTest, DeclaredAttackersKeepTheirTargetKind)
{
    startGame();
    place(players[1], "Test Walker Count", ZoneNames::TABLE);
    Server_Card *walker = place(players[1], "Test Walker", ZoneNames::TABLE);
    Server_Card *goblin = place(players[0], "Test Attacker", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], goblin, players[1]->getPlayerId(), walker->getId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], bear, players[2]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    const int life = lifeOf(players[1]);
    ASSERT_EQ(offers(players[1]).size(), 1) << "one attacker attacks the watcher's planeswalker";
    ASSERT_EQ(resolveCmd(players[1], offers(players[1]).first()), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), life + 1);
}

// A trigger-doubler copy names the same attackers as the original, so both offers pump.
TEST_F(AttackedTargetListTest, TriggerCopyKeepsTheNamedAttackers)
{
    startGame();
    place(players[0], "Test Doubler", ZoneNames::TABLE);
    place(players[0], "Test Captain", ZoneNames::TABLE);
    Server_Card *goblin = place(players[0], "Test Attacker", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], goblin, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], bear, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "identical triggers share one offer token";
    ASSERT_EQ(offers(players[0]).first()->getOfferCount(), 2) << "the doubler copies the declaration trigger";
    for (int member = 0; member < 2; ++member) {
        ASSERT_EQ(offers(players[0]).size(), 1);
        ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk)
            << "the copy names the same attackers (member " << member << ")";
    }
    EXPECT_EQ(powerOf(goblin), 5) << "two +1/+1 pumps";
    EXPECT_EQ(powerOf(bear), 4) << "two +1/+1 pumps";
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(powerOf(goblin), 4) << "one pump undone";
    EXPECT_EQ(powerOf(bear), 3);
}

// The doubler's ValidCause$ is judged on the trigger's own attackers: a Bear attacking another player does not
// double the trigger of a Goblin attacking you.
TEST_F(AttackedTargetListTest, DoublerCauseReadsOnlyTheTriggersAttackers)
{
    startGame();
    place(players[1], "Test Strategist", ZoneNames::TABLE);
    place(players[1], "Test Bear Doubler", ZoneNames::TABLE);
    Server_Card *goblin = place(players[0], "Test Attacker", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], goblin, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], bear, players[2]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    ASSERT_EQ(offers(players[1]).size(), 1);
    EXPECT_EQ(offers(players[1]).first()->getOfferCount(), 1) << "the Bear is not one of the attackers the trigger saw";
}

// #2901 (Witch-king, Sky Scourge): TriggerObjectsAttackers$CardPower sums only the attacking Wraiths, not a
// non-Wraith attacking alongside them.
TEST_F(AttackedTargetListTest, MixedAttackCardPowerCountsOnlyMatchedAttackers)
{
    startGame();
    Server_Card *wraith = place(players[0], "Test Wraith King", ZoneNames::TABLE);
    Server_Card *brute = place(players[0], "Test Brute", ZoneNames::TABLE);
    const int deckBefore = zone(players[0], ZoneNames::DECK)->getCards().size();
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], wraith, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], brute, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 5)
        << "only the 5/5 Wraith counts, not the 4/4 non-Wraith";
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckBefore - 5);
}

// #2901: a trigger-doubler copy keeps the matched attackers list too.
TEST_F(AttackedTargetListTest, MixedAttackCardPowerDoublerKeepsMatchedAttackers)
{
    startGame();
    place(players[0], "Test Doubler", ZoneNames::TABLE);
    Server_Card *wraith = place(players[0], "Test Wraith King", ZoneNames::TABLE);
    Server_Card *brute = place(players[0], "Test Brute", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], wraith, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], brute, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(offers(players[0]).first()->getOfferCount(), 2);
    for (int member = 0; member < 2; ++member) {
        ASSERT_EQ(offers(players[0]).size(), 1);
        ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    }
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 10)
        << "each copy exiles 5 (the Wraith only), not 9";
}

// #2901 (Aloy, Savior of Meridian): TriggerObjectsAttackers$GreatestCardPower takes the greatest power among
// matching artifact creatures only, skipping a bigger non-artifact creature attacking alongside them.
TEST_F(AttackedTargetListTest, MixedAttackGreatestCardPowerCountsOnlyMatchedAttackers)
{
    startGame();
    place(players[0], "Test Aloy", ZoneNames::TABLE);
    Server_Card *artifactBear = place(players[0], "Test Artifact Bear", ZoneNames::TABLE);
    Server_Card *giant = place(players[0], "Test Giant", ZoneNames::TABLE);
    // Arrange the top of the library: Test Brute (MV 4) above Test Artifact Bear (MV 2).
    // Discover 2 skips the MV-4 Brute and finds the MV-2 Artifact Bear; discover 6 would stop on the Brute.
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    auto moveToTop = [&](const QString &name, int targetIdx) -> Server_Card * {
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = targetIdx; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                Server_Card *found = cards[i];
                if (i != targetIdx) {
                    CardToMove move;
                    move.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(players[0]->moveCard(ges, deck, {&move}, deck, targetIdx, 0), Response::RespOk);
                }
                return found;
            }
        }
        ADD_FAILURE() << "missing " << name.toStdString();
        return nullptr;
    };
    Server_Card *topBrute = moveToTop(QStringLiteral("Test Brute"), 0);
    Server_Card *secondArtifactBear = moveToTop(QStringLiteral("Test Artifact Bear"), 1);
    ASSERT_NE(topBrute, nullptr);
    ASSERT_NE(secondArtifactBear, nullptr);

    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], artifactBear, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], giant, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "Discover pauses for cast vs put into hand";
    GameCommand answerCmd;
    auto *resp = answerCmd.MutableExtension(Command_PromptResponse::ext);
    resp->set_prompt_id(game->getPendingResolve()->promptId);
    resp->add_option(1); // put discovered card into hand
    ASSERT_EQ(send(players[0], answerCmd), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::HAND)->getCard(secondArtifactBear->getId()), nullptr)
        << "discover 2 skipped the MV-4 Brute and found the MV-2 Artifact Bear";
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCard(topBrute->getId()), nullptr);
}

// #2901: TriggerObjectsAttackers$Valid keeps the full declaration list (not narrowed by ValidAttackers$).
TEST_F(AttackedTargetListTest, MixedAttackTriggerObjectsAttackersValidKeepsAllAttackers)
{
    startGame();
    place(players[0], "Test Wraith Valid", ZoneNames::TABLE);
    Server_Card *wraith = place(players[0], "Test Wraith", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    const int life = lifeOf(players[0]);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], wraith, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], bear, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life + 1) << "$Valid Bear still sees the Bear alongside the Wraith";
}

} // namespace
