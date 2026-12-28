/** @file api_small_3_test.cpp
 *  @brief API-SMALL-3: Connive, Endure and ProtectionAll (scripted cards), with undo and reconnect.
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

// `RNG_Abstract *rng` is defined by the linked server library; tests only assign it.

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
    {"connive", "Name:Test Connive\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Connive | ValidTgts$ Creature.YouCtrl | "
                "TgtPrompt$ Select target creature you control\n"},
    {"endurer", "Name:Test Endurer\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\nA:AB$ Endure | Cost$ 0 | Num$ 2\n"},
    {"shield", "Name:Test Shield\nManaCost:1 W\nTypes:Instant\nA:SP$ ProtectionAll | ValidCards$ Creature.YouCtrl | "
               "Gains$ Choice | Choices$ AnyColor\n"},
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
        deck.addCard("Test Endurer", "main");
        deck.addCard("Test Shield", "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Forest", "main");
    }
    deck.addCard("Test Thief", "main");
    return deck.writeToString_Native().toStdString();
}

class ApiSmall3Test : public ::testing::Test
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
        server.library.addTokenScript(
            "w_x_x_spirit", "Name:Spirit Token\nManaCost:no cost\nColors:white\nTypes:Creature Spirit\nPT:*/*\n");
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
                        static const QMap<QString, QString> pts = {{"Test Bear", "2/2"},
                                                                   {"Test Ogre", "4/4"},
                                                                   {"Test Dodger", "2/2"},
                                                                   {"Test Dodger Unblock", "2/2"},
                                                                   {"Test Endurer", "1/1"}};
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

/// Answers the newest prompt in @p ges with the option labelled @p label; returns the events of the answer.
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

/// P1b: Connive draws first, so its discard is a paused question; answers it choosing the option for card @p cardId.
static bool
answerPendingCard(Server_Game *game, Server_Player *player, ResponseContainer &rc, int cardId, int *options = nullptr)
{
    const PendingResolve *pending = game->getPendingResolve();
    if (!pending) {
        ADD_FAILURE() << "no question is open";
        return false;
    }
    if (options) {
        *options = pending->spec.options.size();
    }
    for (int i = 0; i < pending->spec.options.size(); ++i) {
        if (pending->spec.options[i].cardId == cardId) {
            Command_PromptResponse answer;
            answer.set_prompt_id(pending->promptId);
            answer.add_option(i);
            GameEventStorage next;
            return player->cmdPromptResponse(answer, rc, next) == Response::RespOk;
        }
    }
    ADD_FAILURE() << "no option for card " << cardId;
    return false;
}

static int plusCounters(Server_Card *card)
{
    return card->getCounter(card->counterIdForType(QStringLiteral("P1P1")));
}

TEST_F(ApiSmall3Test, SupportCheck)
{
    EXPECT_TRUE(supported("DB$ Connive"));
    EXPECT_TRUE(supported("DB$ Connive | ValidTgts$ Creature.YouCtrl | TgtPrompt$ Select target creature you control"));
    EXPECT_TRUE(supported("DB$ Connive | ValidTgts$ Creature.YouCtrl | TargetMin$ 0 | TargetMax$ 1"));
    EXPECT_FALSE(supported("DB$ Connive | ConniveNum$ X"));
    EXPECT_TRUE(supported("DB$ Endure | Num$ 1"));
    EXPECT_FALSE(supported("DB$ Endure | Num$ 1 | ValidTgts$ Creature"));
    EXPECT_TRUE(supported("DB$ ProtectionAll | ValidCards$ Creature.YouCtrl | Gains$ Choice | Choices$ AnyColor"));
    EXPECT_TRUE(supported("DB$ ProtectionAll | ValidCards$ Creature.White+YouCtrl | Gains$ ChosenColor"));
    EXPECT_TRUE(supported("DB$ ProtectionAll | ValidCards$ Creature | Gains$ red,black"));
    EXPECT_TRUE(supported("DB$ ProtectionAll | ValidCards$ Creature | ValidPlayers$ You | Gains$ ChosenColor"));
    EXPECT_TRUE(supported("DB$ ProtectionAll | ValidCards$ Creature | Gains$ TargetedCardColor"));
    EXPECT_TRUE(supported("DB$ ProtectionAll | ValidCards$ Creature | ValidPlayers$ Player | Gains$ ChosenColor"));
    EXPECT_FALSE(supported("DB$ ProtectionAll | ValidCards$ Creature | ValidPlayers$ Enchanted | Gains$ ChosenColor"));
}

/// Test Connive targeting a bear, discarding the ogre from the hand: a nonland card, so a counter; undo restores it
/// all.
TEST_F(ApiSmall3Test, ConniveDiscardingANonlandAddsACounterAndUndoes)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *ogre = place(players[0], "Test Ogre", ZoneNames::HAND);
    Server_Card *spell = place(players[0], "Test Connive", ZoneNames::STACK);
    ASSERT_EQ(aim(players[0], spell, bear), Response::RespOk);
    const QSet<int> handBefore = idsIn(players[0], ZoneNames::HAND);
    const int graveBefore = countIn(players[0], ZoneNames::GRAVE);
    const int libraryBefore = countIn(players[0], ZoneNames::DECK);

    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    int options = 0;
    ASSERT_TRUE(answerPendingCard(game, players[0], rc, ogre->getId(), &options));
    EXPECT_EQ(options, int(handBefore.size()) + 1) << "the hand plus the card already drawn, no blind slot";

    EXPECT_EQ(countIn(players[0], ZoneNames::HAND), int(handBefore.size())) << "drew one, discarded one";
    EXPECT_EQ(countIn(players[0], ZoneNames::DECK), libraryBefore - 1);
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE), graveBefore + 2) << "the spell and the discard";
    EXPECT_EQ(plusCounters(bear), 1);

    ResponseContainer joined(1);
    game->createGameJoinedEvent(players[0], joined, true);
    EXPECT_EQ(plusCounters(bear), 1) << "a reconnect keeps the counter";

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(idsIn(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE), graveBefore);
    EXPECT_EQ(countIn(players[0], ZoneNames::DECK), libraryBefore);
    EXPECT_EQ(plusCounters(bear), 0);
}

/// Discarding a land gives no counter; discarding "the card you draw" works whatever it is.
TEST_F(ApiSmall3Test, ConniveDiscardingALandAddsNoCounter)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *forest = place(players[0], "Forest", ZoneNames::HAND);
    Server_Card *spell = place(players[0], "Test Connive", ZoneNames::STACK);
    ASSERT_EQ(aim(players[0], spell, bear), Response::RespOk);
    const QSet<int> handBefore = idsIn(players[0], ZoneNames::HAND);

    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    ASSERT_TRUE(answerPendingCard(game, players[0], rc, forest->getId()));
    EXPECT_EQ(plusCounters(bear), 0);
    EXPECT_EQ(countIn(players[0], ZoneNames::HAND), int(handBefore.size()));
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(idsIn(players[0], ZoneNames::HAND), handBefore);
}

TEST_F(ApiSmall3Test, ConniveWithAnEmptyHandDiscardsTheDrawnCardWithoutAsking)
{
    startGame();
    ASSERT_EQ(countIn(players[0], ZoneNames::HAND), 0);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    // Whatever is on top of the library is the drawn card; its type decides the counter.
    const bool topIsLand = zone(players[0], ZoneNames::DECK)->getCards().first()->getName() == QString("Forest");
    Server_Card *spell = place(players[0], "Test Connive", ZoneNames::STACK);
    ASSERT_EQ(aim(players[0], spell, bear), Response::RespOk);
    const QSet<int> handBefore = idsIn(players[0], ZoneNames::HAND);

    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(lastPrompt(ges).prompt().options_size(), 0) << "an empty hand leaves only the drawn card: no question";
    EXPECT_EQ(plusCounters(bear), topIsLand ? 0 : 1) << "the drawn card decides the counter";
    EXPECT_EQ(countIn(players[0], ZoneNames::HAND), int(handBefore.size())) << "drew one card and discarded it again";
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(idsIn(players[0], ZoneNames::HAND), handBefore);
}

/// A draw replacement on the battlefield keeps Connive manual, as it keeps the Draw effect manual: nothing is drawn,
/// nothing is asked.
// #2054: the draw goes through the draw replacement gate, so Connive resolves with the "gain 1 life instead" applied:
// nothing is drawn, the only card in hand (a nonland) is discarded, and the creature gets its counter.
TEST_F(ApiSmall3Test, ConniveWithADrawReplacementAppliesTheReplacement)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    place(players[0], "Test Thief", ZoneNames::TABLE);
    place(players[0], "Test Ogre", ZoneNames::HAND);
    Server_Card *spell = place(players[0], "Test Connive", ZoneNames::STACK);
    ASSERT_EQ(aim(players[0], spell, bear), Response::RespOk);
    const int libraryBefore = countIn(players[0], ZoneNames::DECK);
    const int lifeBefore = players[0]->getLifeTotal();

    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    GameEventStorage ges;
    players[0]->cmdResolveCard(cmd, rc, ges);
    EXPECT_EQ(countIn(players[0], ZoneNames::DECK), libraryBefore) << "nothing drawn";
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore + 1) << "the life gain replaced the draw";
    EXPECT_TRUE(idsIn(players[0], ZoneNames::HAND).isEmpty()) << "the Ogre was discarded";
    EXPECT_EQ(plusCounters(bear), 1) << "a nonland was discarded";
}

/// Test Endurer's ability: the counters option, then undo; then the token option, then undo.
TEST_F(ApiSmall3Test, EndureCountersOrSpiritTokenAndUndo)
{
    startGame();
    Server_Card *endurer = place(players[0], "Test Endurer", ZoneNames::TABLE);
    const int tableBefore = countIn(players[0], ZoneNames::TABLE);
    for (const bool token : {false, true}) {
        Command_ActivateAbility activate;
        activate.set_card_id(endurer->getId());
        activate.set_ability_index(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, ges), Response::RespOk);
        Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().last();
        Command_ResolveCard cmd;
        cmd.set_card_id(ability->getId());
        GameEventStorage resolved;
        ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, resolved), Response::RespOk);
        const Event_PromptRequest request = lastPrompt(resolved);
        ASSERT_EQ(request.prompt().options_size(), 2);
        Command_PromptResponse answer;
        answer.set_prompt_id(request.prompt().prompt_id());
        answer.add_option(token ? 1 : 0);
        GameEventStorage third;
        ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, third), Response::RespOk);
        if (token) {
            EXPECT_EQ(plusCounters(endurer), 0);
            ASSERT_EQ(countIn(players[0], ZoneNames::TABLE), tableBefore + 1);
            Server_Card *spirit = nullptr;
            for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
                if (card != endurer) {
                    spirit = card;
                }
            }
            ASSERT_NE(spirit, nullptr);
            EXPECT_EQ(spirit->getPT(), QString("2/2"));
            EXPECT_TRUE(spirit->getName().contains("Spirit"));
        } else {
            EXPECT_EQ(plusCounters(endurer), 2);
            EXPECT_EQ(countIn(players[0], ZoneNames::TABLE), tableBefore);
        }
        ResponseContainer joined(1);
        game->createGameJoinedEvent(players[0], joined, true);
        ASSERT_EQ(undo(), Response::RespOk);
        EXPECT_EQ(plusCounters(endurer), 0);
        EXPECT_EQ(countIn(players[0], ZoneNames::TABLE), tableBefore);
    }
}

/// Test Shield: every creature the caster controls gains protection from the chosen colour; the opponent's does not.
TEST_F(ApiSmall3Test, ProtectionAllGivesOnlyMatchingCreaturesProtectionAndUndoes)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *ogre = place(players[0], "Test Ogre", ZoneNames::TABLE);
    Server_Card *theirs = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Shield", ZoneNames::STACK);
    ASSERT_TRUE(game->getEotBuffs().isEmpty());

    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    GameEventStorage second;
    ASSERT_TRUE(answerLabel(players[0], rc, ges, "Red", second));
    QSet<QPair<int, int>> protectedCards;
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        EXPECT_TRUE(buff.addKeywords.contains("Protection:Card.Red"));
        protectedCards.insert({buff.targetPlayerId, buff.targetCardId});
    }
    const int me = players[0]->getPlayerId();
    EXPECT_EQ(protectedCards, (QSet<QPair<int, int>>{{me, bear->getId()}, {me, ogre->getId()}}));
    EXPECT_FALSE(protectedCards.contains({players[1]->getPlayerId(), theirs->getId()}));

    ResponseContainer joined(1);
    game->createGameJoinedEvent(players[1], joined, true);
    EXPECT_EQ(game->getEotBuffs().size(), 2) << "the buffs are game state: a reconnect keeps them";

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

} // namespace
