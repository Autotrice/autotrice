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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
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
RNG_Abstract *rng = nullptr; // referenced by the server_remote library
#include <QFile>
#include <QProcessEnvironment>
#include <libcockatrice/rules/card_script.h>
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
    {"elf", "Name:Test Elf\nManaCost:G\nTypes:Creature Elf\nPT:2/2\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"dog", "Name:Test Dog\nManaCost:1 G\nTypes:Creature Dog\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

const char *const kFury = "Descendants' Fury";

std::string makeDeck()
{
    DeckList deck;
    deck.addCard(kFury, "main");
    // Attackers come off the library too, so there are spare copies of each type left to reveal.
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Elf", "main");
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Dog", "main");
        deck.addCard("Forest", "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CostSacTriggeredSourcesTest : public ::testing::Test
{
protected:
    std::string furyText;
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
        const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
        if (folder.isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        QFile furyFile(folder + "/d/descendants_fury.txt");
        ASSERT_TRUE(furyFile.open(QIODevice::ReadOnly)) << "descendants_fury.txt";
        furyText = furyFile.readAll().toStdString();
        server.library.addScript("d/descendants_fury", furyText.c_str());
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
                        card->setPT("2/2");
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

    /// The battlefield names of @p player, sorted.
    static QStringList table(Server_Player *player)
    {
        QStringList names;
        for (const Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            names.append(card->getName());
        }
        names.sort();
        return names;
    }

    static QStringList graveyard(Server_Player *player)
    {
        QStringList names;
        for (const Server_Card *card : zone(player, ZoneNames::GRAVE)->getCards()) {
            names.append(card->getName());
        }
        return names;
    }

    /// Fury on the battlefield, one attacker of each name against player 1, combat damage dealt.
    QList<Server_Card *> furyAttack(const QStringList &names)
    {
        QList<Server_Card *> attackers;
        fury = place(players[0], kFury, ZoneNames::TABLE);
        game->setActivePhase(kDeclareAttackers);
        for (const QString &name : names) {
            attackers.append(attack(name));
        }
        toDamage();
        EXPECT_EQ(deal(), Response::RespOk);
        return attackers;
    }

    Response::ResponseCode resolveOffer()
    {
        const QList<Server_Card *> mine = offers(players[0]);
        if (mine.size() != 1) {
            ADD_FAILURE() << "expected one offer, got " << mine.size();
            return Response::RespContextError;
        }
        Command_ResolveCard cmd;
        cmd.set_card_id(mine[0]->getId());
        GameEventStorage ges;
        const Response::ResponseCode code = players[0]->cmdResolveCard(cmd, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Player 0 answers the pending prompt with option @p index.
    void answer(int index)
    {
        ASSERT_NE(game->getPendingResolve(), nullptr);
        Command_PromptResponse response;
        response.set_prompt_id(game->getPendingResolve()->promptId);
        response.add_option(index);
        GameEventStorage ges;
        ResponseContainer rc2(0);
        const Response::ResponseCode code = players[0]->cmdPromptResponse(response, rc2, ges);
        ges.sendToGame(game);
        ASSERT_EQ(code, Response::RespOk);
    }

    /// The index of the pending pick's option for @p card, or -1.
    int optionFor(const Server_Card *card) const
    {
        const PendingResolve *pending = game->getPendingResolve();
        for (int i = 0; pending && i < pending->spec.options.size(); ++i) {
            if (pending->spec.options[i].cardId == card->getId()) {
                return i;
            }
        }
        return -1;
    }

    Server_Card *fury = nullptr;
};

TEST_F(CostSacTriggeredSourcesTest, TheRealScriptIsSupported)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromStdString(furyText));
    ASSERT_FALSE(script.faces.isEmpty());
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    QStringList reasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

TEST_F(CostSacTriggeredSourcesTest, PicksOneOfTheSourcesAndRevealsForItsType)
{
    startGame();
    const QList<Server_Card *> attackers = furyAttack({"Test Elf", "Test Bear"});
    const QStringList before = table(players[0]);
    ASSERT_EQ(resolveOffer(), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "may sacrifice";
    answer(0); // pay
    ASSERT_NE(game->getPendingResolve(), nullptr) << "which of them";
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 2);
    EXPECT_EQ(game->getPendingResolve()->spec.min, 1);
    EXPECT_EQ(game->getPendingResolve()->spec.max, 1);
    const int bear = optionFor(attackers[1]);
    ASSERT_GE(bear, 0);
    answer(bear);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(graveyard(players[0]), QStringList{"Test Bear"});
    // The Elf stayed, and a Bear (the sacrificed creature's type) came from the library: no Dog, no second Elf.
    EXPECT_EQ(table(players[0]), before);

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_TRUE(graveyard(players[0]).isEmpty()) << "one undo takes back the sacrifice and the reveal";
    EXPECT_EQ(table(players[0]), before);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().count(attackers[1]), 1);
}

TEST_F(CostSacTriggeredSourcesTest, TheOtherPickRevealsForTheOtherType)
{
    startGame();
    const QList<Server_Card *> attackers = furyAttack({"Test Elf", "Test Bear"});
    const QStringList before = table(players[0]);
    ASSERT_EQ(resolveOffer(), Response::RespOk);
    answer(0);
    answer(optionFor(attackers[0]));
    EXPECT_EQ(graveyard(players[0]), QStringList{"Test Elf"});
    EXPECT_EQ(table(players[0]), before);
}

TEST_F(CostSacTriggeredSourcesTest, DecliningSacrificesNothing)
{
    startGame();
    furyAttack({"Test Elf", "Test Bear"});
    const QStringList before = table(players[0]);
    const int library = zone(players[0], ZoneNames::DECK)->getCards().size();
    ASSERT_EQ(resolveOffer(), Response::RespOk);
    answer(1); // don't pay
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(graveyard(players[0]).isEmpty());
    EXPECT_EQ(table(players[0]), before);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), library);
}

TEST_F(CostSacTriggeredSourcesTest, ASourceThatLeftIsNotOffered)
{
    startGame();
    const QList<Server_Card *> attackers = furyAttack({"Test Elf", "Test Bear"});
    Server_Card *otherDog = place(players[0], "Test Dog", ZoneNames::TABLE); // no damage: never a choice
    ASSERT_EQ(moveCmd(players[0], attackers[0], ZoneNames::TABLE, ZoneNames::HAND), Response::RespOk);
    ASSERT_EQ(resolveOffer(), Response::RespOk);
    answer(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "one source left: nothing to choose";
    EXPECT_EQ(graveyard(players[0]), QStringList{"Test Bear"});
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().count(otherDog), 1);
}

TEST_F(CostSacTriggeredSourcesTest, WithNoSourceLeftNothingIsAskedOrSacrificed)
{
    startGame();
    const QList<Server_Card *> attackers = furyAttack({"Test Elf", "Test Bear"});
    place(players[0], "Test Dog", ZoneNames::TABLE);
    for (Server_Card *attacker : attackers) {
        ASSERT_EQ(moveCmd(players[0], attacker, ZoneNames::TABLE, ZoneNames::HAND), Response::RespOk);
    }
    const QStringList before = table(players[0]);
    ASSERT_EQ(resolveOffer(), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(graveyard(players[0]).isEmpty());
    EXPECT_EQ(table(players[0]), before);
}

TEST_F(CostSacTriggeredSourcesTest, EachDamagedPlayerOffersOnlyItsOwnSources)
{
    startGame();
    place(players[0], kFury, ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    attack("Test Elf", 1);
    Server_Card *bear = attack("Test Bear", 2);
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    for (int defender : {1, 2}) {
        Command_ConfirmCombat blocks;
        blocks.set_step(Command_ConfirmCombat::BLOCKERS);
        GameEventStorage g2;
        ASSERT_EQ(players[defender]->cmdConfirmCombat(blocks, rc, g2), Response::RespOk);
    }
    ASSERT_EQ(deal(), Response::RespOk);
    // One offer per damaged player, placed one after the other.
    QList<Server_Card *> named;
    for (int round = 0; round < 2; ++round) {
        const QList<Server_Card *> mine = offers(players[0]);
        ASSERT_EQ(mine.size(), 1) << "round " << round;
        ASSERT_EQ(mine[0]->getOfferedEvent().eventSourcePtrs().size(), 1);
        named.append(mine[0]->getOfferedEvent().eventSourcePtrs().first());
        ASSERT_EQ(resolveOffer(), Response::RespOk);
        answer(1); // don't pay
    }
    EXPECT_NE(named[0], named[1]);
    EXPECT_TRUE(named.contains(bear));
}

} // namespace
