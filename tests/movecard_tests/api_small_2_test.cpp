/** @file api_small_2_test.cpp
 *  @brief API-SMALL-2: Learn (rummage and sideboard Lesson), EachDamage and RemoveFromCombat, with the real scripts
 *         of Cram Session, Band Together, Reconnaissance and Gustcloak Harrier, undo and reconnect.
 *  @ingroup Tests
 */
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_combat_restrictions.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QMap>
#include <QProcessEnvironment>
#include <QSet>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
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
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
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

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ogre", "Name:Test Ogre\nManaCost:4 G\nTypes:Creature Ogre\nPT:4/4\n"},
    {"dodger",
     "Name:Test Dodger\nManaCost:1 W\nTypes:Creature Elf\nPT:2/2\nA:AB$ RemoveFromCombat | Cost$ 0 | Defined$ Self\n"},
    {"dodger2", "Name:Test Dodger Unblock\nManaCost:1 W\nTypes:Creature Elf\nPT:2/2\nA:AB$ RemoveFromCombat | Cost$ 0 "
                "| Defined$ Self | UnblockCreaturesBlockedOnlyBy$ Self\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

const char *kReal[] = {"c/cram_session.txt", "b/band_together.txt", "r/reconnaissance.txt", "g/gustcloak_harrier.txt",
                       "e/earthbending_lesson.txt"};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Cram Session", "Band Together", "Reconnaissance", "Gustcloak Harrier"}) {
        for (int i = 0; i < 2; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Ogre", "main");
        deck.addCard("Test Dodger", "main");
        deck.addCard("Test Dodger Unblock", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    deck.addCard("Earthbending Lesson", "side");
    return deck.writeToString_Native().toStdString();
}

class ApiSmall2Test : public ::testing::Test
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
    bool haveReal = false;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (const char *file : kReal) {
            const QString text = realScript(file);
            if (!text.isEmpty()) {
                server.library.addScript(file, text);
                haveReal = true;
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
                        static const QMap<QString, QString> pts = {{"Test Bear", "2/2"},
                                                                   {"Test Ogre", "4/4"},
                                                                   {"Test Dodger", "2/2"},
                                                                   {"Test Dodger Unblock", "2/2"},
                                                                   {"Gustcloak Harrier", "2/2"}};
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

    /// Puts @p name on player 0's battlefield and declares it against player 1.
    Server_Card *attack(const QString &name)
    {
        Server_Card *card = place(players[0], name, ZoneNames::TABLE);
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(1);
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
        return card;
    }

    /// Confirms the attackers, optionally blocks @p attacker with @p blocker, confirms the blockers.
    void toDamage(Server_Card *attacker = nullptr, Server_Card *blocker = nullptr)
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
        ASSERT_EQ(players[1]->cmdConfirmCombat(blocks, rc, g3), Response::RespOk);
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

static Response::ResponseCode aim(Server_Player *player, Server_Card *spell, Server_Card *target)
{
    Command_CreateArrow cmd;
    cmd.set_start_player_id(player->getPlayerId());
    cmd.set_start_zone(spell->getZone()->getName().toStdString());
    cmd.set_start_card_id(spell->getId());
    cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
    cmd.set_target_zone(target->getZone()->getName().toStdString());
    cmd.set_target_card_id(target->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->cmdCreateArrow(cmd, rc, ges);
}

static bool supported(const char *line)
{
    return rules::checkAbilityLink(rules::ScriptAbility::parse(line)).isEmpty();
}

/// The newest prompt request in @p ges (prompt_id 0 when there is none).
static Event_PromptRequest lastPrompt(const GameEventStorage &ges)
{
    Event_PromptRequest request;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext)) {
            const Event_PromptRequest candidate = event.GetExtension(Event_PromptRequest::ext);
            if (candidate.prompt().options_size() > 0) {
                request = candidate;
            }
        }
    }
    return request;
}

static QSet<int> idsIn(Server_Player *player, const char *zone)
{
    QSet<int> ids;
    for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
        ids.insert(card->getId());
    }
    return ids;
}

static int countIn(Server_Player *player, const char *zone)
{
    return int(player->getZones().value(zone)->getCards().size());
}

#define NEED_REAL()                                                                                                    \
    if (!haveReal) {                                                                                                   \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

TEST_F(ApiSmall2Test, SupportCheck)
{
    EXPECT_TRUE(supported("DB$ EachDamage | DefinedDamagers$ ParentTarget | ValidTgts$ Creature | TgtPrompt$ Select "
                          "another target creature | TargetUnique$ True | NumDmg$ Count$CardPower | StackDescription$ "
                          "REP another target creature_{c:ThisTargetedCard}"));
    EXPECT_TRUE(supported("SP$ TargetOnly | TargetMin$ 0 | TargetMax$ 2 | ValidTgts$ Creature.YouCtrl | TgtPrompt$ "
                          "Select up to two target creatures you control | AILogic$ PowerDmg"));
    EXPECT_TRUE(supported("DB$ Learn"));
    EXPECT_FALSE(supported("DB$ Learn | Bogus$ True"));
    EXPECT_TRUE(
        supported("DB$ EachDamage | DefinedDamagers$ ParentTarget | ValidTgts$ Creature | NumDmg$ Count$CardPower"));
    EXPECT_TRUE(supported("DB$ EachDamage | ValidCards$ Creature.YouCtrl | EachToItself$ True | NumDmg$ 2"));
    EXPECT_FALSE(supported("DB$ EachDamage | DefinedDamagers$ ParentTarget | ValidTgts$ Creature,Player | NumDmg$ 2"));
    // (grouped suite: its RNG_Abstract *rng comes from the shared test main)
    EXPECT_TRUE(supported("DB$ EachDamage | DefinedDamagers$ ParentTarget | Defined$ Opponent | NumDmg$ 2"));
    EXPECT_FALSE(supported("DB$ EachDamage | ValidTgts$ Creature | NumDmg$ 2"));
    EXPECT_TRUE(supported("DB$ RemoveFromCombat | Defined$ Self"));
    EXPECT_TRUE(supported("DB$ RemoveFromCombat | ValidTgts$ Creature.attacking+YouCtrl"));
    EXPECT_TRUE(supported("DB$ RemoveFromCombat | Defined$ Self | UnblockCreaturesBlockedOnlyBy$ Self"));
    EXPECT_FALSE(supported("DB$ RemoveFromCombat | ValidTgts$ Player"));
    EXPECT_FALSE(supported("DB$ RemoveFromCombat | Defined$ Self | UnblockCreaturesBlockedOnlyBy$ Remembered"));
}

/// Casts Cram Session (the real script), resolves it and answers the Learn prompts with @p answers (option indexes).
TEST_F(ApiSmall2Test, LearnRummageDiscardsDrawsAndUndoes)
{
    NEED_REAL();
    startGame();
    place(players[0], "Test Bear", ZoneNames::HAND);
    place(players[0], "Test Ogre", ZoneNames::HAND);
    Server_Card *spell = place(players[0], "Cram Session", ZoneNames::STACK);
    const QSet<int> handBefore = idsIn(players[0], ZoneNames::HAND);
    const int graveBefore = countIn(players[0], ZoneNames::GRAVE);
    const int libraryBefore = countIn(players[0], ZoneNames::DECK);
    const int lifeBefore = players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();

    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    Event_PromptRequest mode = lastPrompt(ges);
    ASSERT_EQ(mode.prompt().options_size(), 3) << "fetch the Lesson, rummage, neither";
    Command_PromptResponse answer;
    answer.set_prompt_id(mode.prompt().prompt_id());
    answer.add_option(1); // rummage
    GameEventStorage second;
    ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, second), Response::RespOk);
    Event_PromptRequest pick = lastPrompt(second);
    ASSERT_GT(pick.prompt().options_size(), 0);
    Command_PromptResponse choose;
    choose.set_prompt_id(pick.prompt().prompt_id());
    choose.add_option(0);
    GameEventStorage third;
    ASSERT_EQ(players[0]->cmdPromptResponse(choose, rc, third), Response::RespOk);

    EXPECT_EQ(countIn(players[0], ZoneNames::HAND), int(handBefore.size())) << "discarded one, drew one";
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE), graveBefore + 2) << "the spell and the discard";
    EXPECT_EQ(countIn(players[0], ZoneNames::DECK), libraryBefore - 1);
    EXPECT_EQ(players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(), lifeBefore + 4);

    // A reconnect changes nothing server side: the zones are what they were.
    ResponseContainer joined(1);
    game->createGameJoinedEvent(players[0], joined, true);
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE), graveBefore + 2);

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(idsIn(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE), graveBefore);
    EXPECT_EQ(countIn(players[0], ZoneNames::DECK), libraryBefore);
    EXPECT_EQ(players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(), lifeBefore);
}

TEST_F(ApiSmall2Test, LearnFetchesALessonFromTheSideboardAndUndoPutsItBack)
{
    NEED_REAL();
    startGame();
    ASSERT_EQ(countIn(players[0], ZoneNames::SIDEBOARD), 1);
    place(players[0], "Test Bear", ZoneNames::HAND);
    place(players[0], "Test Ogre", ZoneNames::HAND);
    Server_Card *spell = place(players[0], "Cram Session", ZoneNames::STACK);
    const QSet<int> handBefore = idsIn(players[0], ZoneNames::HAND);
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    Event_PromptRequest mode = lastPrompt(ges);
    Command_PromptResponse answer;
    answer.set_prompt_id(mode.prompt().prompt_id());
    answer.add_option(0); // fetch
    GameEventStorage second;
    ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, second), Response::RespOk);
    Event_PromptRequest pick = lastPrompt(second);
    ASSERT_EQ(pick.prompt().options_size(), 1);
    Command_PromptResponse choose;
    choose.set_prompt_id(pick.prompt().prompt_id());
    choose.add_option(0);
    GameEventStorage third;
    ASSERT_EQ(players[0]->cmdPromptResponse(choose, rc, third), Response::RespOk);

    EXPECT_EQ(countIn(players[0], ZoneNames::SIDEBOARD), 0);
    EXPECT_EQ(countIn(players[0], ZoneNames::HAND), int(handBefore.size()) + 1);
    bool inHand = false;
    for (const Server_Card *card : players[0]->getZones().value(ZoneNames::HAND)->getCards()) {
        inHand = inHand || card->getName() == "Earthbending Lesson";
    }
    EXPECT_TRUE(inHand);
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(countIn(players[0], ZoneNames::SIDEBOARD), 1);
    EXPECT_EQ(idsIn(players[0], ZoneNames::HAND), handBefore);
}

TEST_F(ApiSmall2Test, LearnNeitherChangesNothingButTheLife)
{
    NEED_REAL();
    startGame();
    place(players[0], "Test Bear", ZoneNames::HAND);
    place(players[0], "Test Ogre", ZoneNames::HAND);
    Server_Card *spell = place(players[0], "Cram Session", ZoneNames::STACK);
    const QSet<int> handBefore = idsIn(players[0], ZoneNames::HAND);
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    Command_PromptResponse answer;
    answer.set_prompt_id(lastPrompt(ges).prompt().prompt_id());
    answer.add_option(2);
    GameEventStorage second;
    ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, second), Response::RespOk);
    EXPECT_EQ(idsIn(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(countIn(players[0], ZoneNames::SIDEBOARD), 1);
}

TEST_F(ApiSmall2Test, ReconnaissanceRemovesTheAttackerFromCombatUntapsItAndUndoes)
{
    NEED_REAL();
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *bear = attack("Test Bear");
    bear->setTapped(true);
    ASSERT_TRUE(bear->getAttacking());
    ASSERT_EQ(game->getCombat().getAttacks().size(), 1);
    Server_Card *recon = place(players[0], "Reconnaissance", ZoneNames::TABLE);
    Command_ActivateAbility activate;
    activate.set_card_id(recon->getId());
    activate.set_ability_index(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, ges), Response::RespOk);
    Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(aim(players[0], ability, bear), Response::RespOk);
    Command_ResolveCard cmd;
    cmd.set_card_id(ability->getId());
    GameEventStorage resolved;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, resolved), Response::RespOk);

    EXPECT_TRUE(game->getCombat().getAttacks().isEmpty());
    EXPECT_FALSE(bear->getAttacking());
    EXPECT_FALSE(bear->getTapped());

    ResponseContainer joined(1);
    game->createGameJoinedEvent(players[1], joined, true);
    EXPECT_TRUE(game->getCombat().getAttacks().isEmpty()) << "combat is server state: a reconnect keeps it";

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(game->getCombat().getAttacks().size(), 1);
    EXPECT_TRUE(bear->getAttacking());
    EXPECT_TRUE(bear->getTapped());
}

TEST_F(ApiSmall2Test, RemovedBlockerLeavesTheAttackerBlockedUnlessItWasTheOnlyBlockerAndTheLinkSaysSo)
{
    startGame();
    for (const bool unblock : {false, true}) {
        const char *name = unblock ? "Test Dodger Unblock" : "Test Dodger";
        game->setActivePhase(kDeclareAttackers);
        Server_Card *bear = attack("Test Bear");
        Server_Card *dodger = place(players[1], name, ZoneNames::TABLE);
        dodger->setPT("2/2");
        toDamage(bear, dodger);
        ASSERT_EQ(game->getCombat().getAttacks().size(), 1);
        ASSERT_EQ(game->getCombat().getAttacks().first().blockers.size(), 1);

        Command_ActivateAbility activate;
        activate.set_card_id(dodger->getId());
        activate.set_ability_index(0);
        GameEventStorage ges;
        ASSERT_EQ(players[1]->cmdActivateAbility(activate, rc, ges), Response::RespOk);
        Server_Card *ability = zone(players[1], ZoneNames::STACK)->getCards().last();
        Command_ResolveCard cmd;
        cmd.set_card_id(ability->getId());
        GameEventStorage resolved;
        ASSERT_EQ(players[1]->cmdResolveCard(cmd, rc, resolved), Response::RespOk);
        const CombatAttack attack = game->getCombat().getAttacks().first();
        EXPECT_TRUE(attack.blockers.isEmpty());
        EXPECT_EQ(attack.blocked, !unblock);

        Command_UndoResolve undoCmd;
        GameEventStorage undone;
        ASSERT_EQ(players[1]->cmdUndoResolve(undoCmd, rc, undone), Response::RespOk);
        EXPECT_EQ(game->getCombat().getAttacks().first().blockers.size(), 1);
        EXPECT_TRUE(game->getCombat().getAttacks().first().blocked);
        game->setActivePhase(0);
        GameEventStorage reset;
        combat::reset(game, reset);
    }
}

/// Resolves @p spell and answers its "which arrows are for which effect" question with @p first (option indexes).
static void resolveSplitting(Server_Player *player, Server_Card *spell, const QList<int> &first, ResponseContainer &rc)
{
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(player->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    Command_PromptResponse answer;
    answer.set_prompt_id(lastPrompt(ges).prompt().prompt_id());
    for (int index : first) {
        answer.add_option(index);
    }
    GameEventStorage done;
    ASSERT_EQ(player->cmdPromptResponse(answer, rc, done), Response::RespOk);
}

TEST_F(ApiSmall2Test, BandTogetherEachDamagesTheTargetAndUndoes)
{
    NEED_REAL();
    startGame();
    Server_Card *mine = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *mine2 = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = place(players[1], "Test Ogre", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Band Together", ZoneNames::STACK);
    ASSERT_EQ(aim(players[0], spell, mine), Response::RespOk);
    ASSERT_EQ(aim(players[0], spell, theirs), Response::RespOk);
    resolveSplitting(players[0], spell, {0}, rc);
    EXPECT_EQ(theirs->getDamage(), 2) << "one bear deals its power";
    EXPECT_EQ(mine->getDamage(), 0);
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(theirs->getDamage(), 0);

    Server_Card *spell2 = place(players[0], "Band Together", ZoneNames::STACK);
    ASSERT_EQ(aim(players[0], spell2, mine), Response::RespOk);
    ASSERT_EQ(aim(players[0], spell2, mine2), Response::RespOk);
    ASSERT_EQ(aim(players[0], spell2, theirs), Response::RespOk);
    resolveSplitting(players[0], spell2, {0, 1}, rc);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(theirs->getId()), nullptr) << "2 + 2 damage kills a 4/4";
    ASSERT_EQ(undo(), Response::RespOk);
    ASSERT_NE(zone(players[1], ZoneNames::TABLE)->getCard(theirs->getId()), nullptr);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(theirs->getId())->getDamage(), 0);
}

} // namespace
