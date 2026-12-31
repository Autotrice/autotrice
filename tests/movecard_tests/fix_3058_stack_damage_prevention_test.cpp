/** @file fix_3058_stack_damage_prevention_test.cpp
 *  @brief #3058: "Prevent all damage target instant or sorcery spell would deal this turn" (Hidden Retreat): the
 *         keyword an Effect gives a spell on the stack stops the damage of that spell only. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
    {"retreat",
     "Name:Test Retreat\nManaCost:2 W\nTypes:Enchantment\nA:AB$ Effect | Cost$ 0 | ValidTgts$ Instant,Sorcery | "
     "TgtZone$ Stack | StaticAbilities$ PreventDmg | Stackable$ False | ExileOnMoved$ Stack | RememberObjects$ "
     "TargetedSource\n"
     "SVar:PreventDmg:Mode$ Continuous | AffectedZone$ Stack | Affected$ Card.IsRemembered | AddKeyword$ "
     "Prevent all damage that would be dealt by CARDNAME.\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"quake",
     "Name:Test Quake\nManaCost:R\nTypes:Sorcery\nA:SP$ DamageAll | ValidCards$ Creature | ValidPlayers$ Player "
     "| NumDmg$ 3\n"},
    {"bite",
     "Name:Test Bite\nManaCost:G\nTypes:Sorcery\nA:SP$ Pump | ValidTgts$ Creature.YouCtrl | SubAbility$ DBBite\n"
     "SVar:DBBite:DB$ DealDamage | ValidTgts$ Creature.YouDontCtrl | NumDmg$ 3 | DamageSource$ ParentTarget\n"},
    {"twin", "Name:Test Twin\nManaCost:U U\nTypes:Instant\n"
             "A:SP$ CopySpellAbility | ValidTgts$ Instant,Sorcery | TargetType$ Spell | MayChooseTarget$ True\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        for (const char *name : {"Test Retreat", "Test Bolt", "Test Quake", "Test Bite", "Test Twin", "Test Bear"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class StackPreventionTest : public ::testing::Test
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
        resolveFromUnder(player, command, ges);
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

    /// Player 1 activates @p name at @p spell on player 0's stack and resolves the ability.
    void prevent(const QString &name, Server_Card *spell)
    {
        Server_Card *source = place(players[1], name, ZoneNames::TABLE);
        ASSERT_NE(source, nullptr);
        ASSERT_EQ(activateCmd(players[1], source), Response::RespOk);
        Server_Card *ability = zone(players[1], ZoneNames::STACK)->getCards().last();
        ASSERT_EQ(arrowTo(players[1], ability, players[0], spell), Response::RespOk);
        ASSERT_EQ(resolveCmd(players[1], ability), Response::RespOk) << refusalText().toStdString();
        ASSERT_EQ(game->getEffectStatics().size(), 1);
    }
};

/// Hidden Retreat's shape: only the targeted spell deals no damage.
TEST_F(StackPreventionTest, TheTargetedSpellDealsNoDamageAndAnotherDoes)
{
    startGame();
    Server_Card *other = cast(players[0], "Test Bolt", players[1]);
    Server_Card *bolt = cast(players[0], "Test Bolt", players[1]);
    ASSERT_NO_FATAL_FAILURE(prevent("Test Retreat", bolt));
    ASSERT_EQ(resolveCmd(players[0], bolt), Response::RespOk) << refusalText().toStdString();
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_TRUE(uis[0]->notices.contains(Event_GameLogNotice::DAMAGE_PREVENTED));
    ASSERT_EQ(resolveCmd(players[0], other), Response::RespOk) << refusalText().toStdString();
    EXPECT_EQ(life(players[1]), 37);
}

TEST_F(StackPreventionTest, ASweepThatIsPreventedDamagesNobody)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *quake = cast(players[0], "Test Quake", nullptr);
    ASSERT_NO_FATAL_FAILURE(prevent("Test Retreat", quake));
    ASSERT_EQ(resolveCmd(players[0], quake), Response::RespOk) << refusalText().toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 40);
}

/// A copy is another object (CR 707.10): it still deals its damage.
TEST_F(StackPreventionTest, ACopyOfTheTargetedSpellStillDealsDamage)
{
    startGame();
    Server_Card *bolt = cast(players[0], "Test Bolt", players[1]);
    ASSERT_NO_FATAL_FAILURE(prevent("Test Retreat", bolt));
    Server_Card *twin = cast(players[0], "Test Twin", players[0], bolt);
    ASSERT_EQ(resolveCmd(players[0], twin), Response::RespOk) << refusalText().toStdString();
    ASSERT_EQ(copiesOn(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], copiesOn(players[0]).first()), Response::RespOk) << refusalText().toStdString();
    EXPECT_EQ(life(players[1]), 37);
    ASSERT_EQ(resolveCmd(players[0], bolt), Response::RespOk) << refusalText().toStdString();
    EXPECT_EQ(life(players[1]), 37);
}

TEST_F(StackPreventionTest, UndoOfThePreventionLetsTheSpellDealDamage)
{
    startGame();
    Server_Card *bolt = cast(players[0], "Test Bolt", players[1]);
    ASSERT_NO_FATAL_FAILURE(prevent("Test Retreat", bolt));
    ASSERT_EQ(undoCmd(players[1]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    ASSERT_EQ(resolveCmd(players[0], bolt), Response::RespOk) << refusalText().toStdString();
    EXPECT_EQ(life(players[1]), 37);
}

TEST_F(StackPreventionTest, ThePreventionEndsWithTheTurn)
{
    startGame();
    Server_Card *bolt = cast(players[0], "Test Bolt", players[1]);
    ASSERT_NO_FATAL_FAILURE(prevent("Test Retreat", bolt));
    game->setActivePlayer(players[1]->getPlayerId());
    ASSERT_EQ(arrowTo(players[0], bolt, players[1], nullptr), Response::RespOk); // a new turn removes the arrows
    ASSERT_EQ(resolveCmd(players[0], bolt), Response::RespOk) << refusalText().toStdString();
    EXPECT_EQ(life(players[1]), 37);
}

/// Damage a creature deals because of the spell is the creature's, not the spell's.
TEST_F(StackPreventionTest, DamageACreatureDealsForTheSpellIsNotPrevented)
{
    startGame();
    Server_Card *mine = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *bite = cast(players[0], "Test Bite", players[0], mine);
    ASSERT_EQ(arrowTo(players[0], bite, players[1], theirs), Response::RespOk);
    ASSERT_NO_FATAL_FAILURE(prevent("Test Retreat", bite));
    ASSERT_EQ(resolveCmd(players[0], bite), Response::RespOk) << refusalText().toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
}

/// While the prevention lasts, what every other spell is granted is still known (an unknown grant leaves its cost to
/// the player).
TEST_F(StackPreventionTest, OtherSpellsAreNotLeftUndecided)
{
    startGame();
    Server_Card *bolt = cast(players[0], "Test Bolt", players[1]);
    Server_Card *other = cast(players[0], "Test Bolt", players[1]);
    ASSERT_NO_FATAL_FAILURE(prevent("Test Retreat", bolt));
    const GrantedKeywords targeted = grantedStackKeywordsOf(game, server.library, bolt);
    EXPECT_FALSE(targeted.unknown);
    EXPECT_EQ(targeted.keywords.size(), 1);
    const GrantedKeywords untouched = grantedStackKeywordsOf(game, server.library, other);
    EXPECT_FALSE(untouched.unknown);
    EXPECT_TRUE(untouched.keywords.isEmpty());
}

} // namespace
