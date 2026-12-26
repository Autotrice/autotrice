/** @file t8_743_copy_clone_zone_test.cpp
 *  @brief Clone `CloneZone$ Battlefield`: a filter on the permanent that becomes the copy (CloneEffect skips a
 *         becomer that isn't in that zone). Uses the real Permeating Mass and The Flood of Mars scripts.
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

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ogre", "Name:Test Ogre\nManaCost:4 G\nTypes:Creature Ogre\nPT:4/4\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // A static that gives a card type: the board's types are then not read from the printed cards alone.
    {"typer", "Name:Test Typer\nManaCost:1\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Card.Self+counters_GE3_CHARGE | AddType$ Creature\n"},
    {"gauge", "Name:Test Gauge\nManaCost:2\nTypes:Artifact\n"
              "S:Mode$ Continuous | Affected$ Card.Self | AddType$ Creature | CheckSVar$ Life | SVarCompare$ GE30\n"
              "SVar:Life:Count$YourLifeTotal\n"},
};

/// The Forge cardsfolder: FORGE_CARDSFOLDER is the folder itself, or the Forge checkout root.
QString cardsFolder()
{
    QString root = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (!root.isEmpty() && QFile::exists(root + QStringLiteral("/forge-gui/res/cardsfolder"))) {
        root += QStringLiteral("/forge-gui/res/cardsfolder");
    }
    return root;
}

QString realScript(const char *rel)
{
    QFile file(cardsFolder() + QStringLiteral("/") + QString::fromLatin1(rel));
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Permeating Mass", "The Flood of Mars", "Test Bear", "Test Bear", "Test Ogre",
                             "Dryad Arbor", "Test Typer", "Test Gauge"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8CloneZoneTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        if (cardsFolder().isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (const char *rel : {"p/permeating_mass.txt", "t/the_flood_of_mars.txt", "d/dryad_arbor.txt"}) {
            const QString text = realScript(rel);
            ASSERT_FALSE(text.isEmpty()) << rel;
            server.library.addScript(rel, text);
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

    void startGame()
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
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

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
                        card->setPT(name == "Permeating Mass"     ? "1/3"
                                    : name == "Test Bear"         ? "2/2"
                                    : name == "Test Ogre"         ? "4/4"
                                    : name == "The Flood of Mars" ? "3/3"
                                    : name == "Dryad Arbor"       ? "1/1"
                                                                  : "");
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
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

    Server_Card *attack(const QString &name)
    {
        Server_Card *card = place(players[0], name, ZoneNames::TABLE);
        game->setActivePhase(5); // declare attackers
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(players[1]->getPlayerId());
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
        return card;
    }

    void confirmAttackers()
    {
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    /// Permeating Mass attacks, @p blocker blocks it, combat damage is dealt: returns the offered trigger.
    Server_Card *massHits(Server_Card *&mass, Server_Card *&blocker, const QString &blockerName = "Test Bear")
    {
        mass = attack("Permeating Mass");
        blocker = place(players[1], blockerName, ZoneNames::TABLE);
        confirmAttackers();
        game->setActivePhase(6); // declare blockers
        Command_DeclareBlocker block;
        block.set_card_id(blocker->getId());
        block.set_attacker_player_id(0);
        block.set_attacker_card_id(mass->getId());
        GameEventStorage g2;
        EXPECT_EQ(players[1]->cmdDeclareBlocker(block, rc, g2), Response::RespOk);
        Command_ConfirmCombat blocks;
        blocks.set_step(Command_ConfirmCombat::BLOCKERS);
        GameEventStorage g3;
        EXPECT_EQ(players[1]->cmdConfirmCombat(blocks, rc, g3), Response::RespOk);
        Command_DealCombatDamage cmd;
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDealCombatDamage(cmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        const QList<Server_Card *> mine = offers(players[0]);
        EXPECT_EQ(mine.size(), 1);
        return mine.value(0);
    }

    Response::ResponseCode resolve(Server_Card *offer)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(offer->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->cmdResolveCard(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode undo()
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->cmdUndoResolve(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    void moveTo(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
    }

    /// The Flood of Mars attacks; its trigger is aimed at @p target.
    Server_Card *floodAttacks(Server_Card *&flood, const Server_Card *target)
    {
        flood = attack("The Flood of Mars");
        confirmAttackers();
        const QList<Server_Card *> mine = offers(players[0]);
        EXPECT_EQ(mine.size(), 1);
        Server_Card *offer = mine.value(0);
        if (!offer) {
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(offer->getId());
        cmd->set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd->set_target_zone(target->getZone()->getName().toStdString());
        cmd->set_target_card_id(target->getId());
        GameEventStorage ges;
        EXPECT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        return offer;
    }
};

rules::FaceSupport supportOf(const QString &script)
{
    const auto parsed = rules::CardScript::parse(script);
    return rules::checkSupport(parsed.faces.first());
}

QStringList reasonsOf(const rules::FaceSupport &support)
{
    QStringList reasons;
    for (const auto &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    return reasons;
}

TEST_F(T8CloneZoneTest, RealScriptsAreSupported)
{
    for (const char *rel : {"p/permeating_mass.txt", "t/the_flood_of_mars.txt"}) {
        const rules::FaceSupport support = supportOf(realScript(rel));
        EXPECT_FALSE(support.vetoed) << rel;
        EXPECT_EQ(reasonsOf(support).join(", ").toStdString(), std::string()) << rel;
        for (const auto &ability : support.abilities) {
            EXPECT_TRUE(ability.supported) << rel;
        }
    }
}

TEST_F(T8CloneZoneTest, OtherCloneZoneFormsStayManual)
{
    const QString head = "Name:Probe\nTypes:Creature Spirit\nPT:1/1\nA:";
    for (const char *line : {
             "AB$ Clone | Cost$ 1 | Defined$ Self | CloneZone$ Graveyard | CloneTarget$ ParentTarget",
             "AB$ Clone | Cost$ 1 | ValidTgts$ Creature | CloneZone$ Battlefield",
             "AB$ Clone | Cost$ 1 | Choices$ Creature.Other | CloneZone$ Battlefield",
         }) {
        const QStringList reasons = reasonsOf(supportOf(head + QString::fromLatin1(line) + "\n"));
        EXPECT_TRUE(reasons.contains("param:Clone.CloneZone") || reasons.contains("value:Clone.CloneZone"))
            << line << " -> " << reasons.join(", ").toStdString();
    }
}

// The becomer must be nameable where the link runs: a damage trigger's record, or an earlier link's target.
TEST_F(T8CloneZoneTest, CloneZoneBecomerWithNothingToNameItStaysManual)
{
    const QString head = "Name:Probe\nTypes:Creature Spirit\nPT:1/1\nA:AB$ Clone | Cost$ 1 | Defined$ Self | "
                         "CloneZone$ Battlefield | CloneTarget$ ";
    for (const char *becomer : {"TriggeredTargetLKICopy", "ParentTarget"}) {
        const QStringList reasons = reasonsOf(supportOf(head + QString::fromLatin1(becomer) + "\n"));
        EXPECT_TRUE(reasons.contains("param:Clone.CloneTarget"))
            << becomer << " -> " << reasons.join(", ").toStdString();
    }
}

TEST_F(T8CloneZoneTest, PermeatingMassTurnsTheDamagedCreatureIntoItselfAndUndoes)
{
    startGame();
    Server_Card *mass = nullptr;
    Server_Card *bear = nullptr;
    Server_Card *offer = massHits(mass, bear);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(offer), Response::RespOk);
    EXPECT_EQ(bear->getCopyOf(), QString("Permeating Mass"));
    EXPECT_TRUE(mass->getCopyOf().isEmpty());
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
}

TEST_F(T8CloneZoneTest, PermeatingMassDoesNothingToACreatureThatLeftTheBattlefield)
{
    startGame();
    Server_Card *mass = nullptr;
    Server_Card *bear = nullptr;
    Server_Card *offer = massHits(mass, bear);
    ASSERT_NE(offer, nullptr);
    moveTo(players[1], bear, ZoneNames::TABLE, ZoneNames::GRAVE);
    ASSERT_EQ(resolve(offer), Response::RespOk);
    for (Server_Card *card : zone(players[1], ZoneNames::GRAVE)->getCards()) {
        EXPECT_TRUE(card->getCopyOf().isEmpty());
    }
}

// Not automated: the copy needs Permeating Mass's last-known information once it has left.
TEST_F(T8CloneZoneTest, PermeatingMassThatLeftTheBattlefieldIsCopiedByHand)
{
    startGame();
    Server_Card *mass = nullptr;
    Server_Card *bear = nullptr;
    Server_Card *offer = massHits(mass, bear);
    ASSERT_NE(offer, nullptr);
    moveTo(players[0], mass, ZoneNames::TABLE, ZoneNames::GRAVE);
    EXPECT_NE(resolve(offer), Response::RespOk);
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
    EXPECT_EQ(offers(players[0]).size(), 1) << "the trigger stays for the player";
}

TEST_F(T8CloneZoneTest, FloodOfMarsTurnsTheTargetedCreatureIntoItselfAndUndoes)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *flood = nullptr;
    Server_Card *offer = floodAttacks(flood, bear);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(offer), Response::RespOk);
    const int counterId = bear->counterIdForType(QStringLiteral("FLOOD"));
    EXPECT_EQ(bear->getCounter(counterId), 1);
    EXPECT_EQ(bear->getCopyOf(), QString("The Flood of Mars"));
    EXPECT_TRUE(flood->getCopyOf().isEmpty());
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
    EXPECT_EQ(bear->getCounter(counterId), 0);
}

TEST_F(T8CloneZoneTest, FloodOfMarsMakesATargetedLandAnIslandWithoutCopying)
{
    startGame();
    Server_Card *forest = place(players[1], "Forest", ZoneNames::TABLE);
    Server_Card *flood = nullptr;
    Server_Card *offer = floodAttacks(flood, forest);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(offer), Response::RespOk);
    EXPECT_TRUE(forest->getCopyOf().isEmpty());
    EXPECT_TRUE(serverrules::factsOf(server.library, forest, true).types.contains("Island"));
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_FALSE(serverrules::factsOf(server.library, forest, true).types.contains("Island"));
}

// A Land Creature is a creature and a land. The Clone link runs first, and the Animate link reads its `Land` gate after
// it, as Forge does: the permanent is then a copy of The Flood of Mars, which is no land, so it is not made an Island.
TEST_F(T8CloneZoneTest, FloodOfMarsOnALandCreatureIsReadAfterTheClone)
{
    startGame();
    Server_Card *arbor = place(players[1], "Dryad Arbor", ZoneNames::TABLE);
    Server_Card *flood = nullptr;
    Server_Card *offer = floodAttacks(flood, arbor);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(offer), Response::RespOk);
    EXPECT_EQ(arbor->getCopyOf(), QString("The Flood of Mars"));
    EXPECT_FALSE(serverrules::factsOf(server.library, arbor, true).types.contains("Island"));
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_TRUE(arbor->getCopyOf().isEmpty());
}

// A static that gives a card type is on the board (one tied to a counter count, one tied to a life total): the gates
// on "the target" are read where the earlier links left it, not refused because the earlier Clone might have changed
// what the static reads.
TEST_F(T8CloneZoneTest, FloodOfMarsStillRunsWithATypeGrantingStaticOnTheBoard)
{
    for (const char *granter : {"Test Typer", "Test Gauge"}) {
        SCOPED_TRACE(granter);
        startGame();
        place(players[1], granter, ZoneNames::TABLE);
        Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
        Server_Card *flood = nullptr;
        Server_Card *offer = floodAttacks(flood, bear);
        ASSERT_NE(offer, nullptr);
        ASSERT_EQ(resolve(offer), Response::RespOk);
        EXPECT_EQ(bear->getCopyOf(), QString("The Flood of Mars"));
        ASSERT_EQ(undo(), Response::RespOk);
        EXPECT_TRUE(bear->getCopyOf().isEmpty());
        delete game;
        game = nullptr;
    }
}

TEST_F(T8CloneZoneTest, FloodOfMarsMakesALandAnIslandWithATypeGrantingStaticOnTheBoard)
{
    for (const char *granter : {"Test Typer", "Test Gauge"}) {
        SCOPED_TRACE(granter);
        startGame();
        place(players[1], granter, ZoneNames::TABLE);
        Server_Card *forest = place(players[1], "Forest", ZoneNames::TABLE);
        Server_Card *flood = nullptr;
        Server_Card *offer = floodAttacks(flood, forest);
        ASSERT_NE(offer, nullptr);
        ASSERT_EQ(resolve(offer), Response::RespOk);
        EXPECT_TRUE(serverrules::factsOf(server.library, forest, true).types.contains("Island"));
        ASSERT_EQ(undo(), Response::RespOk);
        EXPECT_FALSE(serverrules::factsOf(server.library, forest, true).types.contains("Island"));
        delete game;
        game = nullptr;
    }
}

} // namespace
