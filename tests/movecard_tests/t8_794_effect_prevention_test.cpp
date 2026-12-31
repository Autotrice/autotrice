/** @file t8_794_effect_prevention_test.cpp
 *  @brief T8-794: the "Prevent all [combat] damage that would be dealt by CARDNAME." sentence an Effect's static
 *         grants (Hunter's Ambush, Shieldmage Elder's spell ability) stops that damage on the server. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_support_damage.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    {"ambush", "Name:Test Ambush\nManaCost:2 G\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ KWPump\n"
               "SVar:KWPump:Mode$ Continuous | AffectedZone$ Battlefield | Affected$ Creature.nonGreen | AddKeyword$ "
               "Prevent all combat damage that would be dealt by CARDNAME.\n"},
    {"elder",
     "Name:Test Elder\nManaCost:5 W\nTypes:Creature Human Wizard\nPT:2/3\n"
     "A:AB$ Effect | Cost$ 0 | ValidTgts$ Card | TargetType$ Spell | TgtZone$ Stack | IsCurse$ True | TgtPrompt$ "
     "Select target spell | RememberObjects$ TargetedSource | StaticAbilities$ STNoDmg | SubAbility$ DBCleanup\n"
     "SVar:STNoDmg:Mode$ Continuous | AffectedZone$ Battlefield,Stack | Affected$ Card.IsRemembered | AddKeyword$ "
     "Prevent all damage that would be dealt by CARDNAME.\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\nColor:Green\n"},
    {"imp", "Name:Test Imp\nManaCost:1 B\nTypes:Creature Imp\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        for (const char *name : {"Test Ambush", "Test Elder", "Test Bolt", "Test Bear", "Test Imp"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class EffectPreventionTest : public ::testing::Test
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

    static int count(Server_Player *player, const char *in, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, in)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    /// Casts @p name for @p player, aimed at @p to (or its card @p target); without a target when @p to is null.
    Server_Card *cast(Server_Player *player, const QString &name, Server_Player *to, Server_Card *target = nullptr)
    {
        Server_Card *spell = place(player, name, ZoneNames::HAND);
        if (!spell) {
            return nullptr;
        }
        EXPECT_EQ(moveCmd(player, {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
        if (to) {
            EXPECT_EQ(arrowTo(player, spell, to, target), Response::RespOk);
        }
        return spell;
    }

    /// Player 1's Test Elder targets @p spell on player 0's stack and resolves the ability.
    void prevent(Server_Card *spell)
    {
        Server_Card *source = place(players[1], "Test Elder", ZoneNames::TABLE);
        ASSERT_NE(source, nullptr);
        ASSERT_EQ(activateCmd(players[1], source), Response::RespOk);
        Server_Card *ability = zone(players[1], ZoneNames::STACK)->getCards().last();
        ASSERT_EQ(arrowTo(players[1], ability, players[0], spell), Response::RespOk);
        ASSERT_EQ(resolveCmd(players[1], ability), Response::RespOk) << refusalText().toStdString();
        ASSERT_EQ(game->getEffectStatics().size(), 1);
    }
};

/// Shieldmage Elder's second ability: only the targeted spell deals no damage.
TEST_F(EffectPreventionTest, TargetedSpellDealsNoDamageAndAnotherDoes)
{
    startGame();
    Server_Card *other = cast(players[0], "Test Bolt", players[1]);
    Server_Card *bolt = cast(players[0], "Test Bolt", players[1]);
    ASSERT_NO_FATAL_FAILURE(prevent(bolt));
    EXPECT_TRUE(grantedStackKeywordsOf(game, server.library, bolt)
                    .keywords.contains(QStringLiteral("Prevent all damage that would be dealt by CARDNAME.")));
    ASSERT_EQ(resolveCmd(players[0], bolt), Response::RespOk) << refusalText().toStdString();
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_TRUE(uis[0]->notices.contains(Event_GameLogNotice::DAMAGE_PREVENTED));
    ASSERT_EQ(resolveCmd(players[0], other), Response::RespOk) << refusalText().toStdString();
    EXPECT_EQ(life(players[1]), 37);
}

/// Hunter's Ambush: the battlefield grant is read for the damage check (nongreen creatures only).
TEST_F(EffectPreventionTest, BattlefieldGrantPreventsDamageFromMatchingCreaturesOnly)
{
    startGame();
    Server_Card *imp = place(players[0], "Test Imp", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *ambush = cast(players[0], "Test Ambush", nullptr);
    ASSERT_EQ(resolveCmd(players[0], ambush), Response::RespOk) << refusalText().toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    const QString combatOnly = QStringLiteral("Prevent all combat damage that would be dealt by CARDNAME.");
    EXPECT_TRUE(combatKeywordsOf(server.library, imp).contains(combatOnly));
    EXPECT_FALSE(combatKeywordsOf(server.library, bear).contains(combatOnly));
    EXPECT_TRUE(effectsupport::effectPreventsDamage(game, server.library, imp, players[0]->getPlayerId(), players[1],
                                                    nullptr, 2, true, nullptr));
    EXPECT_FALSE(effectsupport::effectPreventsDamage(game, server.library, imp, players[0]->getPlayerId(), players[1],
                                                     nullptr, 2, false, nullptr));
    EXPECT_FALSE(effectsupport::effectPreventsDamage(game, server.library, bear, players[0]->getPlayerId(), players[1],
                                                     nullptr, 2, true, nullptr));
}

} // namespace
