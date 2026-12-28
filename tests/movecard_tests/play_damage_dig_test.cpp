/** @file play_damage_dig_test.cpp
 *  @brief Dig `Defined$ TriggeredTarget`, and Dig then Play any number of `cmcLEX` exiled cards, on a damage trigger.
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
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_combat_damage_plan.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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
    {"fang", "Name:Test Fang\nManaCost:1 B\nTypes:Creature Zombie\nPT:3/1\n"
             "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
             "Execute$ TrigExile\n"
             "SVar:TrigExile:DB$ Dig | DigNum$ X | ChangeNum$ All | DestinationZone$ Exile | "
             "RememberChanged$ True | SubAbility$ DBPlay\n"
             "SVar:DBPlay:DB$ Play | Valid$ Card.nonLand+IsRemembered+cmcLEX | ValidSA$ Spell | ValidZone$ Exile | "
             "WithoutManaCost$ True | Amount$ All | Controller$ You | Optional$ True | SubAbility$ DBCleanup\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
             "SVar:X:TriggerCount$DamageAmount\n"},
    {"miller", "Name:Test Miller\nManaCost:1 B\nTypes:Creature Zombie\nPT:3/1\n"
               "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
               "Execute$ TrigExile\n"
               "SVar:TrigExile:DB$ Dig | Defined$ TriggeredTarget | DigNum$ X | ChangeNum$ All | "
               "DestinationZone$ Exile\n"
               "SVar:X:TriggerCount$DamageAmount\n"},
    {"fangkeeper", "Name:Test Keeper\nManaCost:1 B\nTypes:Creature Zombie\nPT:3/1\n"
                   "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
                   "Execute$ TrigExile\n"
                   "SVar:TrigExile:DB$ Dig | Defined$ TriggeredTarget | DigNum$ X | ChangeNum$ All | "
                   "DestinationZone$ Exile | RememberChanged$ True | SubAbility$ DBPlay\n"
                   "SVar:DBPlay:DB$ Play | Valid$ Card.nonLand+IsRemembered+cmcLEX | ValidSA$ Spell | "
                   "ValidZone$ Exile | WithoutManaCost$ True | Amount$ All | Controller$ You | Optional$ True | "
                   "SubAbility$ DBCleanup\n"
                   "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                   "SVar:X:TriggerCount$DamageAmount\n"},
    {"nope", "Name:Test Nope\nManaCost:U\nTypes:Instant\nA:SP$ Counter | TargetType$ Spell | ValidTgts$ Card\n"},
    {"pinger", "Name:Test Pinger\nManaCost:R\nTypes:Creature Goblin\nPT:1/1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ogre", "Name:Test Ogre\nManaCost:4 G\nTypes:Creature Ogre\nPT:4/4\n"},
    {"study", "Name:Test Study\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Fang", "Test Pinger", "Test Bear", "Test Ogre", "Test Study", "Test Miller",
                             "Test Keeper", "Test Nope"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PlayExiledTheirsTest : public ::testing::Test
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
                        static const QMap<QString, QString> pts = {{"Test Fang", "3/1"},   {"Test Miller", "3/1"},
                                                                   {"Test Keeper", "3/1"}, {"Test Pinger", "1/1"},
                                                                   {"Test Bear", "2/2"},   {"Test Ogre", "4/4"}};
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
    Response::ResponseCode
    moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to, int faceDown = -1)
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

    Response::ResponseCode resolve(Server_Card *offer)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(offer->getId());
        GameEventStorage ges;
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }
};

class PlayDamageDigTest : public PlayExiledTheirsTest
{
protected:
    /// Puts @p names on top of @p seat's library, the first one topmost.
    void stackLibrary(int seat, const QStringList &names)
    {
        Server_CardZone *deck = zone(players[seat], ZoneNames::DECK);
        for (int n = int(names.size()) - 1; n >= 0; --n) {
            for (int i = 0; i < deck->getCards().size(); ++i) {
                if (deck->getCards().at(i)->getName() == names[n]) {
                    CardToMove move;
                    move.set_card_id(i);
                    GameEventStorage ges;
                    ASSERT_EQ(players[seat]->moveCard(ges, deck, {&move}, deck, 0, 0), Response::RespOk);
                    break;
                }
            }
        }
    }

    static Event_PromptRequest promptOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    /// Deals the Fang's 3 combat damage, resolves its trigger, says yes, then picks @p picks.
    Response::ResponseCode swing(const QList<unsigned> &picks, const QString &attacker = "Test Fang")
    {
        game->setActivePhase(kDeclareAttackers);
        attack(attacker);
        toDamage();
        EXPECT_EQ(deal(), Response::RespOk);
        const QList<Server_Card *> offered = offers(players[0]);
        EXPECT_EQ(offered.size(), 1);
        if (offered.isEmpty()) {
            return Response::RespContextError;
        }
        Command_ResolveCard cmd;
        cmd.set_card_id(offered.first()->getId());
        GameEventStorage first;
        EXPECT_EQ(players[0]->cmdResolveCard(cmd, rc, first), Response::RespOk);
        Command_PromptResponse yes;
        yes.set_prompt_id(promptOf(first).prompt().prompt_id());
        yes.add_option(0);
        GameEventStorage second;
        EXPECT_EQ(players[0]->cmdPromptResponse(yes, rc, second), Response::RespOk);
        Command_PromptResponse pick;
        pick.set_prompt_id(promptOf(second).prompt().prompt_id());
        for (unsigned option : picks) {
            pick.add_option(option);
        }
        GameEventStorage third;
        return players[0]->cmdPromptResponse(pick, rc, third);
    }

    static QStringList names(Server_Player *player, const char *name)
    {
        QStringList result;
        for (const Server_Card *card : zone(player, name)->getCards()) {
            result.append(card->getName());
        }
        return result;
    }
};

TEST_F(PlayDamageDigTest, CastsAnyNumberUpToTheDamage)
{
    startGame();
    stackLibrary(0, {"Test Bear", "Test Pinger", "Test Ogre"});
    ASSERT_EQ(swing({0, 1}), Response::RespOk);
    // The Ogre costs 5, more than the 3 damage: it stays exiled.
    EXPECT_EQ(names(players[0], ZoneNames::EXILE), QStringList({"Test Ogre"}));
    EXPECT_EQ(names(players[0], ZoneNames::STACK).filter("Test Bear").size(), 1);
    EXPECT_EQ(names(players[0], ZoneNames::STACK).filter("Test Pinger").size(), 1);
}

TEST_F(PlayDamageDigTest, MayCastOnlySome)
{
    startGame();
    stackLibrary(0, {"Test Bear", "Test Pinger", "Test Ogre"});
    ASSERT_EQ(swing({1}), Response::RespOk);
    EXPECT_EQ(names(players[0], ZoneNames::EXILE).size(), 2);
    EXPECT_EQ(names(players[0], ZoneNames::STACK).filter("Test Pinger").size(), 1);
    EXPECT_TRUE(names(players[0], ZoneNames::STACK).filter("Test Bear").isEmpty());
}

TEST_F(PlayDamageDigTest, CastingNoneLeavesThemExiledAndUndoes)
{
    startGame();
    stackLibrary(0, {"Test Bear", "Test Pinger", "Test Ogre"});
    QStringList library = names(players[0], ZoneNames::DECK);
    library.removeOne("Test Fang"); // the attack takes it out of the library
    ASSERT_EQ(swing({}), Response::RespOk);
    EXPECT_EQ(names(players[0], ZoneNames::EXILE).size(), 3);
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(names(players[0], ZoneNames::DECK), library);
}

TEST_F(PlayDamageDigTest, ExilesTheDamagedPlayersTopCardsAndUndoes)
{
    startGame();
    stackLibrary(1, {"Test Bear", "Test Pinger", "Test Ogre"});
    const QStringList library = names(players[1], ZoneNames::DECK);
    game->setActivePhase(kDeclareAttackers);
    attack("Test Miller");
    toDamage();
    ASSERT_EQ(deal(), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolve(offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(names(players[1], ZoneNames::EXILE).size(), 3);
    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(names(players[1], ZoneNames::DECK), library);
}

TEST_F(PlayDamageDigTest, UndoPutsCastCardsBackInTheLibrary)
{
    startGame();
    stackLibrary(0, {"Test Bear", "Test Pinger", "Test Ogre"});
    QStringList library = names(players[0], ZoneNames::DECK);
    library.removeOne("Test Fang");
    ASSERT_EQ(swing({0, 1}), Response::RespOk);
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(names(players[0], ZoneNames::DECK), library);
    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());
}

class CastTheirsTest : public PlayDamageDigTest
{
protected:
    QStringList library;

    /// The Keeper hits player 1, exiles three of their cards and player 0 casts the cards at @p picks.
    void castTheirs(const QList<unsigned> &picks)
    {
        startGame();
        stackLibrary(1, {"Test Bear", "Test Study", "Test Ogre"});
        library = names(players[1], ZoneNames::DECK);
        ASSERT_EQ(swing(picks, "Test Keeper"), Response::RespOk);
    }

    Server_Card *onStack(const QString &name)
    {
        for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }
};

TEST_F(CastTheirsTest, CastsTheDamagedPlayersCardsAndUndoes)
{
    castTheirs({0, 1});
    ASSERT_NE(onStack("Test Bear"), nullptr);
    ASSERT_NE(onStack("Test Study"), nullptr);
    EXPECT_TRUE(onStack("Test Study")->getAnnotation().contains("Owner: B"));
    EXPECT_EQ(names(players[1], ZoneNames::EXILE), QStringList({"Test Ogre"}));

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(names(players[1], ZoneNames::DECK), library);
    EXPECT_TRUE(zone(players[1], ZoneNames::EXILE)->getCards().isEmpty());
    EXPECT_EQ(onStack("Test Bear"), nullptr);
}

TEST_F(CastTheirsTest, SorceryGoesToItsOwnersGraveyardAndUndoes)
{
    castTheirs({1});
    Server_Card *spell = onStack("Test Study") ? onStack("Test Study") : onStack("Test Bear");
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(spell->getName(), "Test Study");
    const int hand = int(zone(players[0], ZoneNames::HAND)->getCards().size());
    ASSERT_EQ(resolve(spell), Response::RespOk);
    EXPECT_EQ(names(players[1], ZoneNames::GRAVE), QStringList({"Test Study"}));
    EXPECT_FALSE(names(players[0], ZoneNames::GRAVE).contains("Test Study"));
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand + 1);

    ASSERT_EQ(undo(), Response::RespOk);
    ASSERT_NE(onStack("Test Study"), nullptr);
    EXPECT_TRUE(zone(players[1], ZoneNames::GRAVE)->getCards().isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand);
    ASSERT_EQ(resolve(onStack("Test Study")), Response::RespOk);
    EXPECT_EQ(names(players[1], ZoneNames::GRAVE), QStringList({"Test Study"}));
}

TEST_F(CastTheirsTest, CounteredSpellGoesToItsOwnersGraveyardAndUndoes)
{
    castTheirs({1});
    Server_Card *study = onStack("Test Study");
    ASSERT_NE(study, nullptr);
    ASSERT_EQ(cast(players[0], "Test Nope"), Response::RespOk);
    Server_Card *nope = onStack("Test Nope");
    ASSERT_NE(nope, nullptr);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(nope->getId());
    arrow.set_target_player_id(players[0]->getPlayerId());
    arrow.set_target_zone(ZoneNames::STACK);
    arrow.set_target_card_id(study->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    ASSERT_EQ(resolve(nope), Response::RespOk);
    EXPECT_EQ(names(players[1], ZoneNames::GRAVE), QStringList({"Test Study"}));
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), QStringList({"Test Nope"}));

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_NE(onStack("Test Study"), nullptr);
    EXPECT_NE(onStack("Test Nope"), nullptr);
    EXPECT_TRUE(zone(players[1], ZoneNames::GRAVE)->getCards().isEmpty());
}

TEST_F(CastTheirsTest, AClientCommandStillCannotMoveASpellToAnotherPlayer)
{
    castTheirs({1});
    Server_Card *study = onStack("Test Study");
    ASSERT_NE(study, nullptr);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(players[0]->getPlayerId());
    cmd->set_start_zone(ZoneNames::STACK);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(study->getId());
    cmd->set_target_player_id(players[1]->getPlayerId());
    cmd->set_target_zone(ZoneNames::GRAVE);
    GameEventStorage ges;
    EXPECT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespContextError);
}

TEST_F(CastTheirsTest, IsFullyAutomated)
{
    startGame();
    const rules::CardScriptLibrary::Lookup found = server.library.find("Test Keeper");
    ASSERT_NE(found.script, nullptr);
    const rules::FaceSupport support = rules::checkSupport(found.script->faces.first());
    for (const rules::AbilitySupport &ability : support.abilities) {
        EXPECT_TRUE(ability.reasons.isEmpty()) << ability.reasons.join(", ").toStdString();
    }
}

} // namespace
