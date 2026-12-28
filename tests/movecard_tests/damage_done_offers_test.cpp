/** @file damage_done_offers_test.cpp
 *  @brief DamageDone triggers offered when damage is dealt (TRIG-S7b): combat damage and the Damage effect.
 *         Has its own scripts and deck; scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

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

#include <QList>
#include <QMap>
#include <iostream>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/response_combat_damage_plan.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
// The global `RNG_Abstract *rng` is defined by the shared movecard_rng helper, not here.
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/rules/script_support.h>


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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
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
    {"scout",
     "Name:Test Scout\nManaCost:G\nTypes:Creature Elf\nPT:2/2\n"
     "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
     "Execute$ TrigLife | TriggerDescription$ Whenever CARDNAME deals combat damage to a player, gain 1 life.\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"brawler", "Name:Test Brawler\nManaCost:G\nTypes:Creature Elf\nPT:2/2\n"
                "T:Mode$ DamageDone | ValidSource$ Card.Self | CombatDamage$ True | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"guard", "Name:Test Guard Dog\nManaCost:G\nTypes:Creature Dog\nPT:1/4\n"
              "T:Mode$ DamageDone | ValidSource$ Creature | ValidTarget$ Card.Self | CombatDamage$ True | "
              "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"watcher", "Name:Test Watcher\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ DamageDone | ValidSource$ Creature.YouCtrl | ValidTarget$ Player.Opponent | "
                "CombatDamage$ True | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"pack", "Name:Test Pack Banner\nManaCost:2\nTypes:Artifact\n"
             "T:Mode$ DamageDoneOnce | ValidSource$ Creature.YouCtrl | ValidTarget$ Player | CombatDamage$ True | "
             "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"rod", "Name:Test Lightning Rod\nManaCost:2\nTypes:Artifact\n"
            "T:Mode$ DamageDone | ValidSource$ Card | ValidTarget$ You | CombatDamage$ False | "
            "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"zap", "Name:Test Zap\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | Cost$ R | Defined$ You | NumDmg$ 2\n"},
    {"odd", "Name:Test Odd Scout\nManaCost:G\nTypes:Creature Elf\nPT:2/2\n"
            "T:Mode$ DamageDone | ValidSource$ Card.Self | Bogus$ True | CombatDamage$ True | Execute$ TrigLife\n"
            "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"biter", "Name:Test Biter\nManaCost:2 G\nTypes:Creature Beast\nPT:3/3\n"
              "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
              "Execute$ TrigToken | TriggerDescription$ Whenever CARDNAME deals combat damage to a player, create that "
              "many tokens.\n"
              "SVar:TrigToken:DB$ Token | TokenAmount$ X | TokenScript$ g_1_1_saproling | TokenOwner$ You\n"
              "SVar:X:TriggerCount$DamageAmount\n"},
    {"specter", "Name:Test Specter\nManaCost:1 B B\nTypes:Creature Specter\nPT:2/2\n"
                "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Opponent | Execute$ TrigDiscard | "
                "TriggerZones$ Battlefield | TriggerDescription$ Whenever CARDNAME deals damage to an opponent, that "
                "player discards a card at random.\n"
                "SVar:TrigDiscard:DB$ Discard | Defined$ TriggeredTarget | NumCards$ 1 | Mode$ Random\n"},
    {"basilisk",
     "Name:Test Basilisk\nManaCost:2 G\nTypes:Creature Basilisk\nPT:1/1\n"
     "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Creature | TriggerZones$ Battlefield | "
     "Execute$ TrigDestroy | TriggerDescription$ Whenever CARDNAME deals damage to a creature, destroy it.\n"
     "SVar:TrigDestroy:DB$ Destroy | Defined$ TriggeredTargetLKICopy\n"},
    {"ruiner", "Name:Test Ruiner\nManaCost:2 R\nTypes:Creature Dragon\nPT:2/2\n"
               "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | TriggerZones$ Battlefield | "
               "Execute$ TrigDestroy | TriggerDescription$ Whenever CARDNAME deals damage to a player, destroy target "
               "artifact that player controls.\n"
               "SVar:TrigDestroy:DB$ Destroy | ValidTgts$ Artifact.ControlledBy TriggeredTarget\n"},
    {"souls", "Name:Test Souls\nManaCost:1 B\nTypes:Creature Spirit\nPT:1/4\n"
              "T:Mode$ DamageDone | ValidSource$ Card | ValidTarget$ Card.Self | CombatDamage$ True | "
              "Execute$ TrigDrain | TriggerDescription$ Whenever CARDNAME is dealt combat damage, the attacking "
              "player loses that much life.\n"
              "SVar:TrigDrain:DB$ LoseLife | Defined$ AttackingPlayer | LifeAmount$ X\n"
              "SVar:X:TriggerCount$DamageAmount\n"},
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\n"},
    {"ogre", "Name:Test Ogre\nManaCost:4 G\nTypes:Creature Ogre\nPT:4/4\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Scout", "Test Brawler", "Test Guard Dog", "Test Watcher", "Test Pack Banner",
                             "Test Lightning Rod", "Test Zap", "Test Odd Scout", "Test Specter", "Test Ogre",
                             "Test Bear", "Test Biter", "Test Basilisk", "Test Ruiner", "Test Souls", "Test Rock"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Scout", "main");
        deck.addCard("Test Zap", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DamageDoneOffersTest : public ::testing::Test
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
        server.library.addTokenScript("g_1_1_saproling", "Name:Saproling Token\nManaCost:no cost\nColors:green\nTypes:Creature Saproling\nPT:1/1\nOracle:\n");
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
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
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        // The server only knows P/T from the client's card database; tests set it.
                        static const QMap<QString, QString> pts = {{"Test Bear", "2/2"},      {"Test Scout", "2/2"},
                                                                   {"Test Brawler", "2/2"},   {"Test Odd Scout", "2/2"},
                                                                   {"Test Guard Dog", "1/4"}, {"Test Souls", "1/4"}, {"Test Ogre", "4/4"},
                                                                   {"Test Biter", "3/3"},     {"Test Specter", "2/2"},
                                                                   {"Test Basilisk", "1/1"},  {"Test Ruiner", "2/2"}};
                        card->setPT(pts.value(name));
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// A client's Command_MoveCard of @p card from @p from to the same player's @p to.
    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to,
                                   int faceDown = -1)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        CardToMove *item = cmd->mutable_cards_to_move()->add_card();
        item->set_card_id(card->getId());
        if (faceDown >= 0) {
            item->set_face_down(faceDown != 0);
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Draws @p name into @p player's hand and casts it.
    Response::ResponseCode cast(Server_Player *player, const QString &name, int faceDown = -1)
    {
        Server_Card *card = place(player, name, ZoneNames::HAND);
        return card ? moveCmd(player, card, ZoneNames::HAND, ZoneNames::STACK, faceDown) : Response::RespNameNotFound;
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

    int noticeCount(Event_GameLogNotice::NoticeType type) const
    {
        return int(uis[0]->notices.count(int(type)));
    }

    static constexpr int kDeclareAttackers = 5;
    static constexpr int kDeclareBlockers = 6;

    /// Puts @p name on player 0's battlefield and declares it against player @p defender.
    Server_Card *attack(const QString &name, int defender = 1)
    {
        Server_Card *card = place(players[0], name, ZoneNames::TABLE);
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(players[defender]->getPlayerId());
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
        return card;
    }

    /// Confirms the attackers, optionally blocks @p attacker with @p blocker, confirms the blockers.
    void toDamage(Server_Card *attacker = nullptr, Server_Card *blocker = nullptr, int defender = 1)
    {
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        game->setActivePhase(kDeclareBlockers);
        if (blocker) {
            Command_DeclareBlocker block;
            block.set_card_id(blocker->getId());
            block.set_attacker_player_id(0);
            block.set_attacker_card_id(attacker->getId());
            GameEventStorage g2;
            ASSERT_EQ(players[1]->cmdDeclareBlocker(block, rc, g2), Response::RespOk);
        }
        Command_ConfirmCombat blocks;
        blocks.set_step(Command_ConfirmCombat::BLOCKERS);
        GameEventStorage g3;
        ASSERT_EQ(players[defender]->cmdConfirmCombat(blocks, rc, g3), Response::RespOk);
    }

    Response::ResponseCode deal()
    {
        Command_DealCombatDamage cmd;
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->cmdDealCombatDamage(cmd, rc, ges);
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
};

TEST_F(DamageDoneOffersTest, SelfTriggerIsOfferedForCombatDamageToAPlayer)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *scout = attack("Test Scout");
    toDamage();
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "nothing before the damage";
    ASSERT_EQ(deal(), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine[0]->getName(), "Test Scout");
    EXPECT_EQ(mine[0]->getOfferedTriggerSource(), scout);
    EXPECT_TRUE(offers(players[1]).isEmpty());
}

TEST_F(DamageDoneOffersTest, DamageAmountTokensMatchTheCombatDamageDealt)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    attack("Test Biter");
    toDamage();
    ASSERT_EQ(deal(), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 37);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine[0]->getOfferedEventAmount(), 3);
    const int before = zone(players[0], ZoneNames::TABLE)->getCards().size();
    Command_ResolveCard cmd;
    cmd.set_card_id(mine[0]->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    int saprolings = 0;
    for (const Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        saprolings += card->getName() == "Saproling Token" ? 1 : 0;
    }
    EXPECT_EQ(saprolings, 3);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), before + 3);
}

TEST_F(DamageDoneOffersTest, UndoingTheDealRemovesItsOffers)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    attack("Test Scout");
    toDamage();
    ASSERT_EQ(deal(), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(DamageDoneOffersTest, AResolvedOfferIsNotTouchedByUndo)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    attack("Test Scout");
    toDamage();
    ASSERT_EQ(deal(), Response::RespOk);
    Command_ResolveCard cmd;
    cmd.set_card_id(offers(players[0]).first()->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(players[0]->getLifeTotal(), 41);
}

TEST_F(DamageDoneOffersTest, TargetFilterSeparatesPlayersFromCreatures)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *scout = attack("Test Scout");
    Server_Card *ogre = place(players[1], "Test Ogre", ZoneNames::TABLE);
    toDamage(scout, ogre);
    ASSERT_EQ(deal(), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the scout hit a creature, its trigger names a player";
}

TEST_F(DamageDoneOffersTest, AKilledSourceStillOffersItsTrigger)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *brawler = attack("Test Brawler");
    Server_Card *ogre = place(players[1], "Test Ogre", ZoneNames::TABLE);
    toDamage(brawler, ogre);
    ASSERT_EQ(deal(), Response::RespOk);
    int onTable = 0;
    for (const Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        onTable += card->getName() == "Test Brawler" ? 1 : 0;
    }
    EXPECT_EQ(onTable, 0) << "the ogre killed it";
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(DamageDoneOffersTest, WatchersJudgeSourceControllerAndTarget)
{
    startGame();
    place(players[0], "Test Watcher", ZoneNames::TABLE);
    place(players[1], "Test Watcher", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    attack("Test Bear");
    toDamage();
    ASSERT_EQ(deal(), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "its controller's creature hit an opponent";
    EXPECT_TRUE(offers(players[1]).isEmpty()) << "the damaged player's watcher wants its own creatures";
}

TEST_F(DamageDoneOffersTest, ADamagedCreatureSeesItself)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *bear = attack("Test Bear");
    Server_Card *dog = place(players[1], "Test Guard Dog", ZoneNames::TABLE);
    toDamage(bear, dog);
    ASSERT_EQ(deal(), Response::RespOk);
    EXPECT_EQ(offers(players[1]).size(), 1);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

// Defined$ AttackingPlayer on combat damage: the turn player, recorded even though the scope never flags it.
TEST_F(DamageDoneOffersTest, AttackingPlayerIsTheTurnPlayerOnCombatDamageToABlocker)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *bear = attack("Test Bear");
    Server_Card *souls = place(players[1], "Test Souls", ZoneNames::TABLE);
    toDamage(bear, souls);
    ASSERT_EQ(deal(), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[1]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine[0]->getOfferedEvent().attackerController, players[0]->getPlayerId());
    Command_ResolveCard cmd;
    cmd.set_card_id(mine[0]->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[1]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 38) << "the attacking player loses the 2 damage dealt";
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(DamageDoneOffersTest, OnceOffersOncePerDealAndEachSourceOffersTheOtherMode)
{
    startGame();
    place(players[0], "Test Pack Banner", ZoneNames::TABLE);
    place(players[0], "Test Watcher", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    attack("Test Bear");
    attack("Test Bear");
    toDamage();
    ASSERT_EQ(deal(), Response::RespOk);
    int pack = 0, watcher = 0;
    for (const Server_Card *offer : offers(players[0])) {
        pack += offer->getName() == "Test Pack Banner" ? offer->getOfferCount() : 0;
        watcher += offer->getName() == "Test Watcher" ? offer->getOfferCount() : 0;
    }
    EXPECT_EQ(pack, 1) << "one or more creatures dealt damage";
    EXPECT_EQ(watcher, 2) << "one per creature (grouped members of one token)";
}

TEST_F(DamageDoneOffersTest, UnsupportedShapesOfferNothing)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    attack("Test Odd Scout");
    toDamage();
    ASSERT_EQ(deal(), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(DamageDoneOffersTest, DamageFromASpellIsOfferedAndUndoRemovesIt)
{
    startGame();
    place(players[0], "Test Lightning Rod", ZoneNames::TABLE);
    ASSERT_EQ(cast(players[0], "Test Zap"), Response::RespOk);
    Server_Card *zap = zone(players[0], ZoneNames::STACK)->getCards().last();
    Command_ResolveCard cmd;
    cmd.set_card_id(zap->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 38);
    ASSERT_EQ(offers(players[0]).size(), 1) << "noncombat damage to you";
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

// DISCARD-TRIGGERED: Defined$ TriggeredTarget names the player the damage went to, not the trigger's controller.
TEST_F(DamageDoneOffersTest, TriggeredTargetDiscardHitsTheDamagedPlayer)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    place(players[0], "Test Ogre", ZoneNames::HAND);
    place(players[1], "Test Bear", ZoneNames::HAND);
    attack("Test Specter");
    toDamage();
    ASSERT_EQ(deal(), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    Command_ResolveCard cmd;
    cmd.set_card_id(mine[0]->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 0);
    ASSERT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().first()->getName(), "Test Bear");
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 1) << "the controller discards nothing";
}

// DISCARD-TRIGGERED: with three players, TriggeredTarget is the player the damage went to, not the first opponent.
TEST_F(DamageDoneOffersTest, TriggeredTargetDiscardHitsTheThirdPlayerItDamaged)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    place(players[1], "Test Ogre", ZoneNames::HAND);
    place(players[2], "Test Bear", ZoneNames::HAND);
    attack("Test Specter", 2);
    toDamage(nullptr, nullptr, 2);
    ASSERT_EQ(deal(), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    Command_ResolveCard cmd;
    cmd.set_card_id(mine[0]->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(zone(players[2], ZoneNames::HAND)->getCards().size(), 0);
    ASSERT_EQ(zone(players[2], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[2], ZoneNames::GRAVE)->getCards().first()->getName(), "Test Bear");
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 1) << "the other opponent discards nothing";
}

// TRIGGERED-TARGET-2: Defined$ TriggeredTargetLKICopy names the permanent the damage went to.
TEST_F(DamageDoneOffersTest, TriggeredTargetCardIsTheDamagedCreature)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *basilisk = attack("Test Basilisk");
    Server_Card *ogre = place(players[1], "Test Ogre", ZoneNames::TABLE);
    toDamage(basilisk, ogre);
    ASSERT_EQ(deal(), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    Command_ResolveCard cmd;
    cmd.set_card_id(mine[0]->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    ASSERT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().first()->getName(), "Test Ogre");
}

// TRIGGERED-TARGET-2: ControlledBy TriggeredTarget in a ValidTgts filter: only the damaged player's artifact is legal.
TEST_F(DamageDoneOffersTest, ControlledByTriggeredTargetLimitsTheTargets)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *mine = place(players[0], "Test Rock", ZoneNames::TABLE);
    Server_Card *theirs = place(players[1], "Test Rock", ZoneNames::TABLE);
    attack("Test Ruiner");
    toDamage();
    ASSERT_EQ(deal(), Response::RespOk);
    const QList<Server_Card *> found = offers(players[0]);
    ASSERT_EQ(found.size(), 1);
    ASSERT_NE(mine, nullptr);
    ASSERT_NE(theirs, nullptr);
    auto aim = [&](const Server_Card *target) {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(0);
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(found[0]->getId());
        arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        arrow.set_target_zone(target->getZone()->getName().toStdString());
        arrow.set_target_card_id(target->getId());
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    };
    Command_ResolveCard cmd;
    cmd.set_card_id(found[0]->getId());
    aim(mine);
    {
        GameEventStorage ges;
        players[0]->cmdResolveCard(cmd, rc, ges);
    }
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 2)
        << "the controller's own artifact is not a legal target";
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
}

// TRIGGERED-TARGET-2: the damaged player's artifact is a legal target and is destroyed.
TEST_F(DamageDoneOffersTest, ControlledByTriggeredTargetAllowsTheDamagedPlayersArtifact)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *mine = place(players[0], "Test Rock", ZoneNames::TABLE);
    Server_Card *theirs = place(players[1], "Test Rock", ZoneNames::TABLE);
    attack("Test Ruiner");
    toDamage();
    ASSERT_EQ(deal(), Response::RespOk);
    const QList<Server_Card *> found = offers(players[0]);
    ASSERT_EQ(found.size(), 1);
    ASSERT_NE(mine, nullptr);
    ASSERT_NE(theirs, nullptr);
    auto aim = [&](const Server_Card *target) {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(0);
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(found[0]->getId());
        arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        arrow.set_target_zone(target->getZone()->getName().toStdString());
        arrow.set_target_card_id(target->getId());
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    };
    Command_ResolveCard cmd;
    cmd.set_card_id(found[0]->getId());
    aim(theirs);
    {
        GameEventStorage ges;
        players[0]->cmdResolveCard(cmd, rc, ges);
    }
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
}

TEST_F(DamageDoneOffersTest, CombatDamageIsNotNoncombatDamage)
{
    startGame();
    place(players[1], "Test Lightning Rod", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    attack("Test Bear");
    toDamage();
    ASSERT_EQ(deal(), Response::RespOk);
    EXPECT_TRUE(offers(players[1]).isEmpty());
}

TEST_F(DamageDoneOffersTest, LifeTypedByHandOffersNothing)
{
    startGame();
    place(players[0], "Test Lightning Rod", ZoneNames::TABLE);
    GameEventStorage ges;
    players[0]->changeLife(-2, ges);
    ges.sendToGame(game);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(DamageDoneOffersTest, AutomationOffOffersNothing)
{
    startGame(false);
    place(players[0], "Test Scout", ZoneNames::TABLE);
    place(players[0], "Test Lightning Rod", ZoneNames::TABLE);
    EXPECT_EQ(deal(), Response::RespFunctionNotAllowed) << "combat damage is not automated";
    ASSERT_EQ(cast(players[0], "Test Zap"), Response::RespOk);
    Server_Card *zap = zone(players[0], ZoneNames::STACK)->getCards().last();
    Command_ResolveCard cmd;
    cmd.set_card_id(zap->getId());
    GameEventStorage ges;
    players[0]->cmdResolveCard(cmd, rc, ges);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

} // namespace
