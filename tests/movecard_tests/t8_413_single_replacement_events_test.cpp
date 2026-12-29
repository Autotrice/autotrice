/** @file t8_413_single_replacement_events_test.cpp
 *  @brief Single replacement events: Leader, Super-Genius (connive), Twinning Staff (copy a spell) and Kenessos
 *         (scry). The R: lines mirror the Forge scripts; the real scripts are checked when FORGE_CARDSFOLDER is set.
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

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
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
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr;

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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"connive", "Name:Test Connive\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Connive | ValidTgts$ Creature\n"},
    // The R: lines and SVars of Leader, Super-Genius.
    {"leader", "Name:Test Leader\nManaCost:2 U U\nTypes:Creature Gamma Villain\nPT:1/3\n"
               "R:Event$ Connive | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl | ReplaceWith$ DBDraw\n"
               "SVar:DBDraw:DB$ Draw | SubAbility$ DBConnive\n"
               "SVar:DBConnive:DB$ Connive | Defined$ ReplacedCard\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"twin", "Name:Test Twin\nManaCost:U U\nTypes:Instant\n"
             "A:SP$ CopySpellAbility | ValidTgts$ Instant,Sorcery | TargetType$ Spell\n"},
    // The R: line and SVars of Twinning Staff.
    {"staff", "Name:Test Staff\nManaCost:3\nTypes:Artifact\n"
              "R:Event$ CopySpell | ActiveZones$ Battlefield | ValidPlayer$ You | ValidSpell$ Spell | "
              "ReplaceWith$ AddOneMore\n"
              "SVar:AddOneMore:DB$ ReplaceEffect | VarName$ Amount | VarValue$ X\n"
              "SVar:X:ReplaceCount$Amount/Plus.1\n"},
    {"scry", "Name:Test Scry\nManaCost:U\nTypes:Sorcery\nA:SP$ Scry\n"},
    {"surveil", "Name:Test Surveil\nManaCost:U\nTypes:Sorcery\nA:SP$ Surveil\n"},
    // The R: line and SVars of Kenessos, Priest of Thassa.
    {"priest", "Name:Test Priest\nManaCost:1 G U\nTypes:Creature Merfolk Cleric\nPT:1/3\n"
               "R:Event$ Scry | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ ScryP1\n"
               "SVar:ScryP1:DB$ ReplaceEffect | VarName$ Num | VarValue$ X\n"
               "SVar:X:ReplaceCount$Num/Plus.1\n"},
    // A scry line the server can't apply.
    {"augur", "Name:Test Augur\nManaCost:2 U\nTypes:Creature Spirit\nPT:2/6\n"
              "R:Event$ Scry | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ DrawInstead\n"
              "SVar:DrawInstead:DB$ Draw | NumCards$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Connive", "Test Leader", "Test Bolt", "Test Twin", "Test Staff",
                             "Test Scry", "Test Surveil", "Test Priest", "Test Augur"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class SingleReplacementTest : public ::testing::Test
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
                if (cards[index]->getName() != name || from == to) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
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

    Event_PromptRequest lastPrompt; ///< The prompt the last command asked, if any.

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        lastPrompt = Event_PromptRequest();
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                lastPrompt = event.GetExtension(Event_PromptRequest::ext);
            }
        }
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode drawCmd(Server_Player *player, int number)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(number);
        return send(player, command);
    }

    Response::ResponseCode tapCmd(Server_Player *player, Server_Card *card, bool tapped)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card ? card->getId() : -1);
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value(tapped ? "1" : "0");
        return send(player, command);
    }

    Response::ResponseCode activateCmd(Server_Player *player, Server_Card *card, int index = 0)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(index);
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    /// A client's Command_MoveCard of @p cards in one command, from @p from to the same player's @p to.
    Response::ResponseCode
    moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode lifeCmd(Server_Player *player, int delta)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_IncCounter::ext);
        cmd->set_counter_id(0);
        cmd->set_delta(delta);
        return send(player, command);
    }

    Response::ResponseCode arrowCmd(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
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

    /// An arrow from @p source on @p from's stack to a card (on whatever zone it is in) or, with no card, to @p to.
    Response::ResponseCode arrowTo(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        if (target) {
            cmd->set_target_zone(target->getZone()->getName().toStdString());
            cmd->set_target_card_id(target->getId());
        }
        return send(from, command);
    }

    static QList<Server_Card *> copiesOn(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->getDestroyOnZoneChange() && !card->isOfferedTrigger() && !card->isOfferedAbility()) {
                result.append(card);
            }
        }
        return result;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static QList<Server_Arrow *> arrowsFrom(Server_Player *player, const Server_Card *card)
    {
        QList<Server_Arrow *> result;
        for (Server_Arrow *arrow : player->getArrows()) {
            if (arrow->getStartCard() == card) {
                result.append(arrow);
            }
        }
        return result;
    }

    /// Player 0 casts Test Connive on their own bear with @p leaders Leaders on @p owner's battlefield.
    Server_Card *connive(int owner, bool leader)
    {
        startGame();
        Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
        if (leader) {
            place(players[owner], "Test Leader", ZoneNames::TABLE);
        }
        Server_Card *spell = place(players[0], "Test Connive", ZoneNames::STACK);
        place(players[0], "Forest", ZoneNames::HAND); // so there is always a choice of what to discard
        deckBefore = int(zone(players[0], ZoneNames::DECK)->getCards().size());
        handBefore = int(zone(players[0], ZoneNames::HAND)->getCards().size());
        EXPECT_EQ(arrowTo(players[0], spell, players[0], bear), Response::RespOk);
        EXPECT_EQ(resolveCmd(players[0], spell), Response::RespOk);
        return bear;
    }

    int deckBefore = 0;
    int handBefore = 0;

    /// Answers the open discard question with its first option.
    bool discardFirst()
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            ADD_FAILURE() << "no question is open";
            return false;
        }
        GameCommand command;
        auto *reply = command.MutableExtension(Command_PromptResponse::ext);
        reply->set_prompt_id(pending->promptId);
        reply->add_option(0);
        return send(players[0], command) == Response::RespOk;
    }

    /// Player 0 copies their own bolt with Test Twin, with a Staff on @p owner's battlefield (-1: none).
    int copiesWithStaff(int owner)
    {
        startGame();
        if (owner >= 0) {
            place(players[owner], "Test Staff", ZoneNames::TABLE);
        }
        Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::STACK);
        Server_Card *twin = place(players[0], "Test Twin", ZoneNames::STACK);
        EXPECT_EQ(arrowTo(players[0], twin, players[0], bolt), Response::RespOk);
        EXPECT_EQ(resolveCmd(players[0], twin), Response::RespOk);
        return int(copiesOn(players[0]).size());
    }

    /// The number of cards offered when player 0 resolves @p spellName, with a Priest on @p owner's battlefield.
    int looked(const char *spellName, int owner)
    {
        startGame();
        if (owner >= 0) {
            place(players[owner], "Test Priest", ZoneNames::TABLE);
        }
        Server_Card *spell = place(players[0], spellName, ZoneNames::STACK);
        EXPECT_EQ(resolveCmd(players[0], spell), Response::RespOk);
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            return 0;
        }
        QSet<int> cards;
        for (const auto &option : pending->spec.options) {
            cards.insert(option.cardId);
        }
        return int(cards.size());
    }

    static int plusCounters(Server_Card *card)
    {
        return card->getCounter(card->counterIdForType(QStringLiteral("P1P1")));
    }
};

} // namespace

namespace
{

QString realScriptText(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

QString vetoesOf(const char *file)
{
    const QString text = realScriptText(QString::fromLatin1(file));
    if (text.isEmpty()) {
        return QStringLiteral("<no script>");
    }
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList out = support.vetoReasons;
    for (const auto &ability : support.abilities) {
        out.append(ability.reasons);
    }
    return out.join(QLatin1Char(','));
}

#define NEED_FORGE()                                                                                                   \
    if (realScriptText("b/bear_cub.txt").isEmpty() && realScriptText("l/leader_super_genius.txt").isEmpty()) {         \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

} // namespace

TEST(T8_413RealScripts, LeaderSuperGeniusParsesFully)
{
    NEED_FORGE();
    EXPECT_EQ(vetoesOf("l/leader_super_genius.txt"), QString());
}

TEST(T8_413RealScripts, TwinningStaffParsesFully)
{
    NEED_FORGE();
    EXPECT_EQ(vetoesOf("t/twinning_staff.txt"), QString());
}

// The Scry line is read; the card stays manual for the bottoming link of its activated Dig.
TEST(T8_413RealScripts, KenessosIsBlockedOnlyByItsDigBottoming)
{
    NEED_FORGE();
    EXPECT_EQ(vetoesOf("k/kenessos_priest_of_thassa.txt").toStdString(),
              "param:ChangeZone.LibraryPosition,param:ChangeZone.OptionalPrompt,"
              "zone:ChangeZone.Destination.Library");
}

TEST_F(SingleReplacementTest, LeaderDrawsACardBeforeTheConnive)
{
    Server_Card *bear = connive(0, true);
    const auto deckSize = [this] { return int(zone(players[0], ZoneNames::DECK)->getCards().size()); };
    const auto handSize = [this] { return int(zone(players[0], ZoneNames::HAND)->getCards().size()); };
    EXPECT_EQ(deckSize(), deckBefore - 2) << "the Leader's draw and the connive's";
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.min, 1) << "one discard: the connive is still connive 1";
    ASSERT_TRUE(discardFirst());
    EXPECT_EQ(handSize(), handBefore + 1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(deckSize(), deckBefore) << "both draws undone";
    EXPECT_EQ(handSize(), handBefore);
    EXPECT_EQ(plusCounters(bear), 0);
}

TEST_F(SingleReplacementTest, AnOpponentsLeaderDoesNotAddADraw)
{
    connive(1, true);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(int(zone(players[0], ZoneNames::DECK)->getCards().size()), deckBefore - 1);
}

TEST_F(SingleReplacementTest, TwinningStaffMakesOneMoreCopy)
{
    EXPECT_EQ(copiesWithStaff(0), 2);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(copiesOn(players[0]).isEmpty());
}

TEST_F(SingleReplacementTest, AnOpponentsStaffAddsNoCopy)
{
    EXPECT_EQ(copiesWithStaff(1), 1);
}

TEST_F(SingleReplacementTest, ScryBonusLooksAtOneMoreCard)
{
    EXPECT_EQ(looked("Test Scry", 0), 2);
}

TEST_F(SingleReplacementTest, ScryBonusIsNotAnOpponents)
{
    EXPECT_EQ(looked("Test Scry", 1), 1);
}

TEST_F(SingleReplacementTest, ScryBonusDoesNotTouchSurveil)
{
    EXPECT_EQ(looked("Test Surveil", 0), 1);
}

TEST_F(SingleReplacementTest, AScryLineTheServerCannotApplyRefusesTheScry)
{
    startGame();
    place(players[0], "Test Augur", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Scry", ZoneNames::STACK);
    resolveCmd(players[0], spell);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::STACK));
}
