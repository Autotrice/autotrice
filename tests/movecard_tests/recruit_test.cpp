/** @file api_small_3_test.cpp
 *  @brief Recruit (DB$ Recruit, built on the Connive handler): token for a nonland discard, none for a land, the drawn
 * card, a token doubler, undo, refused forms.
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ogre", "Name:Test Ogre\nManaCost:4 G\nTypes:Creature Ogre\nPT:4/4\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"recruit", "Name:Test Recruit\nManaCost:1 W\nTypes:Sorcery\nA:SP$ Recruit\n"},
    {"recruit_other",
     "Name:Test Recruit Other\nManaCost:1 W\nTypes:Sorcery\nA:SP$ Recruit | Defined$ Player.Opponent\n"},
    {"recruit_num", "Name:Test Recruit Num\nManaCost:1 W\nTypes:Sorcery\nA:SP$ Recruit | Num$ 2\n"},
    {"recruit_tgt", "Name:Test Recruit Tgt\nManaCost:1 W\nTypes:Sorcery\nA:SP$ Recruit | ValidTgts$ Creature\n"},
    {"connive", "Name:Test Connive\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Connive | ValidTgts$ Creature.YouCtrl | "
                "TgtPrompt$ Select target creature you control\n"},
    {"doubler", "Name:Test Doubler\nManaCost:3 G\nTypes:Enchantment\nR:Event$ CreateToken | ActiveZones$ Battlefield | "
                "ValidToken$ Card.YouCtrl | ReplaceWith$ DoubleToken | EffectOnly$ True\nSVar:DoubleToken:DB$ "
                "ReplaceToken | Type$ Amount\n"},
    {"thief", "Name:Test Thief\nManaCost:2 U\nTypes:Creature Rogue\nPT:2/2\n"
              "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ DBGain | "
              "Description$ gain life instead\nSVar:DBGain:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Ogre", "main");
        deck.addCard("Test Connive", "main");
        deck.addCard("Test Recruit", "main");
        deck.addCard("Test Recruit Other", "main");
        deck.addCard("Test Recruit Num", "main");
        deck.addCard("Test Recruit Tgt", "main");
        deck.addCard("Test Doubler", "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Forest", "main");
    }
    deck.addCard("Test Thief", "main");
    return deck.writeToString_Native().toStdString();
}

class RecruitTest : public ::testing::Test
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
        server.library.addTokenScript("w_1_1_human_soldier",
                                      "Name:Human Soldier Token\nManaCost:no cost\nColors:white\n"
                                      "Types:Creature Human Soldier\nPT:1/1\nOracle:\n");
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
                        static const QMap<QString, QString> pts = {
                            {"Test Bear", "2/2"}, {"Test Ogre", "4/4"}, {"Test Thief", "2/2"}};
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

static bool supported(const char *line)
{
    return rules::checkAbilityLink(rules::ScriptAbility::parse(line)).isEmpty();
}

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

static bool answerLabel(Server_Player *player,
                        ResponseContainer &rc,
                        const GameEventStorage &ges,
                        const QString &label,
                        GameEventStorage &next)
{
    const Event_PromptRequest request = lastPrompt(ges);
    for (int i = 0; i < request.prompt().options_size(); ++i) {
        if (QString::fromStdString(request.prompt().options(i).label()) == label) {
            Command_PromptResponse answer;
            answer.set_prompt_id(request.prompt().prompt_id());
            answer.add_option(i);
            return player->cmdPromptResponse(answer, rc, next) == Response::RespOk;
        }
    }
    ADD_FAILURE() << "no option " << label.toStdString();
    return false;
}

static int soldiers(Server_Player *player)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QLatin1String("Human Soldier Token") || card->getName().contains("Human Soldier")) {
            ++n;
        }
    }
    return n;
}

/// Puts a card called @p name on top of @p player's library (from the library or the hand).
static void putOnTop(Server_Player *player, const QString &name)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
        Server_CardZone *source = player->getZones().value(from);
        const QList<Server_Card *> cards = source->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            if (cards[index]->getName() != name) {
                continue;
            }
            CardToMove move;
            move.set_card_id(index);
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, source, {&move}, deck, 0, 0), Response::RespOk);
            ASSERT_EQ(deck->getCards().first()->getName(), name);
            return;
        }
    }
    FAIL() << "no " << name.toStdString();
}

TEST_F(RecruitTest, SupportCheck)
{
    EXPECT_TRUE(supported("DB$ Recruit"));
    EXPECT_TRUE(supported("SP$ Recruit | Cost$ 1 W"));
    EXPECT_FALSE(supported("DB$ Recruit | Defined$ Player.Opponent"));
    EXPECT_FALSE(supported("DB$ Recruit | Num$ 2"));
    EXPECT_FALSE(supported("DB$ Recruit | ValidTgts$ Creature"));
    EXPECT_FALSE(supported("DB$ Recruit | ConditionCheckSVar$ X | ConditionSVarCompare$ GE1"));
    EXPECT_TRUE(supported("DB$ Connive")) << "connive is untouched";
}

/// Test Recruit with an ogre in hand, discarding the ogre: a nonland card, so a 1/1 white Human Soldier.
TEST_F(RecruitTest, DiscardingANonlandCreatesATokenAndUndoes)
{
    startGame();
    place(players[0], "Test Ogre", ZoneNames::HAND);
    Server_Card *spell = place(players[0], "Test Recruit", ZoneNames::STACK);
    const QSet<int> handBefore = idsIn(players[0], ZoneNames::HAND);
    const QSet<int> tableBefore = idsIn(players[0], ZoneNames::TABLE);
    const int graveBefore = countIn(players[0], ZoneNames::GRAVE);
    const int libraryBefore = countIn(players[0], ZoneNames::DECK);

    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    const Event_PromptRequest request = lastPrompt(ges);
    ASSERT_GT(request.prompt().options_size(), 1);
    EXPECT_EQ(QString::fromStdString(request.prompt().options(request.prompt().options_size() - 1).label()),
              QString("The card you draw"));
    EXPECT_FALSE(QString::fromStdString(request.prompt().text()).contains("Forest")) << "the draw is not revealed";
    GameEventStorage second;
    ASSERT_TRUE(answerLabel(players[0], rc, ges, "Test Ogre", second));

    EXPECT_EQ(countIn(players[0], ZoneNames::HAND), int(handBefore.size())) << "drew one, discarded one";
    EXPECT_EQ(countIn(players[0], ZoneNames::DECK), libraryBefore - 1);
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE), graveBefore + 2) << "the spell and the discard";
    EXPECT_EQ(soldiers(players[0]), 1);
    Server_Card *token = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (!tableBefore.contains(card->getId())) {
            token = card;
        }
    }
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getPT(), QString("1/1"));
    EXPECT_EQ(token->getColor(), QString("w"));

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(idsIn(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(idsIn(players[0], ZoneNames::TABLE), tableBefore);
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE), graveBefore);
    EXPECT_EQ(countIn(players[0], ZoneNames::DECK), libraryBefore);
}

TEST_F(RecruitTest, DiscardingALandCreatesNoToken)
{
    startGame();
    place(players[0], "Forest", ZoneNames::HAND);
    Server_Card *spell = place(players[0], "Test Recruit", ZoneNames::STACK);
    const QSet<int> handBefore = idsIn(players[0], ZoneNames::HAND);
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    GameEventStorage second;
    ASSERT_TRUE(answerLabel(players[0], rc, ges, "Forest", second));
    EXPECT_EQ(soldiers(players[0]), 0);
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(idsIn(players[0], ZoneNames::HAND), handBefore);
}

/// The drawn card is the discard: with a nonland on top it makes a token, with a land on top it does not.
TEST_F(RecruitTest, DiscardingTheDrawnCardDecidesAtExecution)
{
    for (const QString top : {QString("Test Ogre"), QString("Forest")}) {
        delete game;
        game = nullptr;
        startGame();
        place(players[0], "Forest", ZoneNames::HAND);
        putOnTop(players[0], top);
        Server_Card *spell = place(players[0], "Test Recruit", ZoneNames::STACK);
        putOnTop(players[0], top);
        const QSet<int> handBefore = idsIn(players[0], ZoneNames::HAND);
        const QSet<int> tableBefore = idsIn(players[0], ZoneNames::TABLE);
        const int libraryBefore = countIn(players[0], ZoneNames::DECK);
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
        GameEventStorage second;
        ASSERT_TRUE(answerLabel(players[0], rc, ges, "The card you draw", second));
        EXPECT_EQ(soldiers(players[0]), top == "Forest" ? 0 : 1) << top.toStdString();
        EXPECT_EQ(idsIn(players[0], ZoneNames::HAND), handBefore) << "the hand is unchanged";
        EXPECT_EQ(countIn(players[0], ZoneNames::DECK), libraryBefore - 1);
        ASSERT_EQ(undo(), Response::RespOk);
        EXPECT_EQ(idsIn(players[0], ZoneNames::HAND), handBefore);
        EXPECT_EQ(idsIn(players[0], ZoneNames::TABLE), tableBefore);
        EXPECT_EQ(countIn(players[0], ZoneNames::DECK), libraryBefore);
    }
}

TEST_F(RecruitTest, AnEmptyHandDiscardsTheDrawnCardWithoutAsking)
{
    for (const QString top : {QString("Test Ogre"), QString("Forest")}) {
        delete game;
        game = nullptr;
        startGame();
        ASSERT_EQ(countIn(players[0], ZoneNames::HAND), 0);
        Server_Card *spell = place(players[0], "Test Recruit", ZoneNames::STACK);
        putOnTop(players[0], top);
        const QSet<int> handBefore = idsIn(players[0], ZoneNames::HAND);
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
        EXPECT_EQ(lastPrompt(ges).prompt().options_size(), 0);
        EXPECT_EQ(soldiers(players[0]), top == "Forest" ? 0 : 1);
        ASSERT_EQ(undo(), Response::RespOk);
        EXPECT_EQ(idsIn(players[0], ZoneNames::HAND), handBefore);
        EXPECT_EQ(soldiers(players[0]), 0);
    }
}

/// A token doubler on the battlefield doubles the Soldier; undo removes both.
TEST_F(RecruitTest, ATokenDoublerMakesTwoSoldiers)
{
    startGame();
    place(players[0], "Test Doubler", ZoneNames::TABLE);
    place(players[0], "Test Ogre", ZoneNames::HAND);
    Server_Card *spell = place(players[0], "Test Recruit", ZoneNames::STACK);
    const QSet<int> tableBefore = idsIn(players[0], ZoneNames::TABLE);
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    GameEventStorage second;
    ASSERT_TRUE(answerLabel(players[0], rc, ges, "Test Ogre", second));
    EXPECT_EQ(soldiers(players[0]), 2);
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(idsIn(players[0], ZoneNames::TABLE), tableBefore);
}

/// A land discard with a doubler out still makes nothing.
TEST_F(RecruitTest, ADoublerWithALandDiscardMakesNothing)
{
    startGame();
    place(players[0], "Test Doubler", ZoneNames::TABLE);
    place(players[0], "Forest", ZoneNames::HAND);
    Server_Card *spell = place(players[0], "Test Recruit", ZoneNames::STACK);
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    GameEventStorage second;
    ASSERT_TRUE(answerLabel(players[0], rc, ges, "Forest", second));
    EXPECT_EQ(soldiers(players[0]), 0);
}

TEST_F(RecruitTest, ADrawReplacementKeepsRecruitManual)
{
    startGame();
    place(players[0], "Test Thief", ZoneNames::TABLE);
    place(players[0], "Test Ogre", ZoneNames::HAND);
    Server_Card *spell = place(players[0], "Test Recruit", ZoneNames::STACK);
    const QSet<int> handBefore = idsIn(players[0], ZoneNames::HAND);
    const int libraryBefore = countIn(players[0], ZoneNames::DECK);
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    GameEventStorage ges;
    players[0]->cmdResolveCard(cmd, rc, ges);
    EXPECT_EQ(idsIn(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(countIn(players[0], ZoneNames::DECK), libraryBefore);
    EXPECT_EQ(soldiers(players[0]), 0);
}

/// Connive gives a counter and never a token.
TEST_F(RecruitTest, ConniveStillCountersAndMakesNoToken)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *ogre = place(players[0], "Test Ogre", ZoneNames::HAND);
    Server_Card *spell = place(players[0], "Test Connive", ZoneNames::STACK);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(players[0]->getPlayerId());
    arrow.set_target_zone(ZoneNames::TABLE);
    arrow.set_target_card_id(bear->getId());
    {
        ResponseContainer arc(0);
        GameEventStorage agesto;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, arc, agesto), Response::RespOk);
    }
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    // Connive draws first, so the discard is a paused question over the real hand.
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    Command_PromptResponse answer;
    answer.set_prompt_id(pending->promptId);
    for (int i = 0; i < pending->spec.options.size(); ++i) {
        if (pending->spec.options[i].cardId == ogre->getId()) {
            answer.add_option(i);
        }
    }
    GameEventStorage second;
    ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, second), Response::RespOk);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType(QStringLiteral("P1P1"))), 1);
    EXPECT_EQ(soldiers(players[0]), 0);
}

} // namespace
