/** @file train_t8_736_must_target_test.cpp
 *  @brief T8-736: `Mode$ MustTarget` (Flagbearer) statics. Made-up cards.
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/cant_target.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spellcast.h>
#include <libcockatrice/rules/turn_history.h>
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
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                notices.append(notice.notice_type());
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    refusals.append(QString::fromStdString(notice.reason()));
                }
            }
        }
    }
    QList<int> notices;
    QStringList refusals;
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
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"flag", "Name:Test Standard Bearer\nManaCost:1 W\nTypes:Creature Human Flagbearer\nPT:1/1\n"
             "S:Mode$ MustTarget | ValidSA$ Spell.OppCtrl,Activated.OppCtrl | ValidTarget$ Flagbearer | ValidZone$ "
             "Battlefield | "
             "Description$ Must target a Flagbearer.\n"},
    {"raise", "Name:Test Raise\nManaCost:B\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ValidTgts$ Creature\n"},
    {"twin", "Name:Test Twin\nManaCost:R\nTypes:Instant\n"
             "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 1 | SubAbility$ DBTwo\n"
             "SVar:DBTwo:DB$ DealDamage | ValidTgts$ Creature | NumDmg$ 1\n"},
    {"upto", "Name:Test Upto\nManaCost:R\nTypes:Instant\n"
             "A:SP$ DealDamage | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 1 | NumDmg$ 1\n"},
    {"deny", "Name:Test Deny\nManaCost:U\nTypes:Instant\n"
             "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bolt", "Test Raise", "Test Twin", "Test Upto", "Test Deny", "Test Standard Bearer",
                             "Test Bear", "Test Bear", "Test Bear", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class MustTargetTest : public ::testing::Test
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

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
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

    /// Shows @p face on @p card, as the client's face attribute does.
    Response::ResponseCode setFace(Server_Player *player, Server_Card *card, const QString &face)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrActiveFace);
        cmd->set_attr_value(face.toStdString());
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

    /// The server's refusals sent to the first player, for a failing assertion's message.
    QString refusalText() const
    {
        return uis[0] ? uis[0]->refusals.join(QStringLiteral("; ")) : QString();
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
};
} // namespace

/// Player 1 casts a bolt at @p aim (a card) or at player 0 when null, with player 0 holding a Flagbearer and a bear.
TEST_F(MustTargetTest, AnOpponentMustTargetTheFlagbearerWhenAbleAndMayNotPickTheBear)
{
    startGame();
    Server_Card *flag = place(players[0], "Test Standard Bearer", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[1], "Test Bolt", ZoneNames::HAND);
    ASSERT_NE(flag, nullptr);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[1], bolt, players[0], bear), Response::RespOk);
    EXPECT_NE(resolveCmd(players[1], bolt), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::STACK)->getCards().size(), 1) << "refused: the bolt stays for a new arrow";
}

TEST_F(MustTargetTest, ChoosingTheFlagbearerIsAllowed)
{
    startGame();
    Server_Card *flag = place(players[0], "Test Standard Bearer", ZoneNames::TABLE);
    place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[1], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[1], bolt, players[0], flag), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[1], bolt), Response::RespOk) << refusalText().toStdString();
    EXPECT_TRUE(zone(players[1], ZoneNames::STACK)->getCards().isEmpty());
}

TEST_F(MustTargetTest, TheControllersOwnSpellsAreNotBound)
{
    startGame();
    place(players[0], "Test Standard Bearer", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[0], bear), Response::RespOk);
    EXPECT_EQ(resolveCmd(players[0], bolt), Response::RespOk) << refusalText().toStdString();
}

TEST_F(MustTargetTest, WithoutAFlagbearerOnTheBattlefieldAnyTargetStands)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[1], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[1], bolt, players[0], bear), Response::RespOk);
    EXPECT_EQ(resolveCmd(players[1], bolt), Response::RespOk) << refusalText().toStdString();
}

TEST_F(MustTargetTest, ASpellAimedAtAnotherZoneIsNotBoundByABattlefieldFlagbearer)
{
    startGame();
    place(players[0], "Test Standard Bearer", ZoneNames::TABLE);
    Server_Card *dead = place(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *raise = place(players[1], "Test Raise", ZoneNames::HAND);
    ASSERT_NE(dead, nullptr);
    ASSERT_EQ(moveCmd(players[1], {raise}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[1], raise, players[0], dead), Response::RespOk);
    EXPECT_EQ(resolveCmd(players[1], raise), Response::RespOk) << refusalText().toStdString();
}

TEST_F(MustTargetTest, AFlagbearerThatEntersAfterTheSpellWasCastDoesNotBindItsTargets)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[1], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[1], bolt, players[0], bear), Response::RespOk);
    place(players[0], "Test Standard Bearer", ZoneNames::TABLE); // in response: the choice was already legal
    EXPECT_EQ(resolveCmd(players[1], bolt), Response::RespOk) << refusalText().toStdString();
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1) << "the bolt killed the bear";
}

TEST_F(MustTargetTest, OneFlagbearerAmongTwoLinksSatisfiesTheRuleForTheWholeSpell)
{
    startGame();
    Server_Card *flag = place(players[0], "Test Standard Bearer", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *twin = place(players[1], "Test Twin", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[1], {twin}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[1], twin, players[0], bear), Response::RespOk);
    ASSERT_EQ(arrowTo(players[1], twin, players[0], flag), Response::RespOk);
    EXPECT_EQ(resolveCmd(players[1], twin), Response::RespOk) << refusalText().toStdString();
}

TEST_F(MustTargetTest, AnUpToSpellThatTookNoTargetStillMustTakeALegalFlagbearer)
{
    startGame();
    Server_Card *flag = place(players[0], "Test Standard Bearer", ZoneNames::TABLE);
    Server_Card *upto = place(players[1], "Test Upto", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[1], {upto}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    EXPECT_NE(resolveCmd(players[1], upto), Response::RespOk);
    EXPECT_EQ(flag->getDamage(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::STACK)->getCards().size(), 1) << "refused: the spell stays for an arrow";
}

TEST_F(MustTargetTest, AnUpToSpellWithNoFlagbearerMayTakeNoTarget)
{
    startGame();
    place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *upto = place(players[1], "Test Upto", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[1], {upto}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(resolveCmd(players[1], upto), Response::RespOk) << refusalText().toStdString();
}

TEST_F(MustTargetTest, ACounterspellIsNotBoundByABattlefieldFlagbearer)
{
    startGame();
    place(players[0], "Test Standard Bearer", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *deny = place(players[1], "Test Deny", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(moveCmd(players[1], {deny}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[1], deny, players[0], bolt), Response::RespOk);
    EXPECT_EQ(resolveCmd(players[1], deny), Response::RespOk) << refusalText().toStdString();
}

TEST(MustTargetParse, OnlyTheFormsTheServerRunsAreRead)
{
    using rules::ScriptAbility;
    const auto must = [](const char *line) {
        return rules::MustTargetStatic::parse(ScriptAbility::parse(QString::fromLatin1(line)));
    };
    EXPECT_TRUE(must("Mode$ MustTarget | ValidSA$ Spell.OppCtrl,Activated.OppCtrl | ValidTarget$ Flagbearer | "
                     "ValidZone$ Battlefield")
                    .isSupported());
    EXPECT_FALSE(must("Mode$ MustTarget | ValidSA$ Spell.OppCtrl | ValidTarget$ Flagbearer | ValidZone$ Graveyard")
                     .isSupported());
    EXPECT_FALSE(
        must("Mode$ MustTarget | ValidSA$ Triggered | ValidTarget$ Flagbearer | ValidZone$ Battlefield").isSupported());
    EXPECT_FALSE(must("Mode$ MustTarget | ValidSA$ Spell | ValidTarget$ Flagbearer | ValidZone$ Battlefield | Bogus$ 1")
                     .isSupported());
}
