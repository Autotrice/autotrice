/** @file t8_748_count_expr_set_forms_server_test.cpp
 *  @brief `Count$ValidSideboard` on a live static (the controller's own sideboard only), and a cast trigger gated on
 *  `CastSA>Count$xPaid` for a spell paid with `Sac<X/Creature>` (Plumb the Forbidden).
 *  @ingroup Tests
 */

#include "game/game_config.h"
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
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

namespace
{

class QuietRng : public RNG_Abstract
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
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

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
    {"cardboard_carapace",
     "Name:Cardboard Carapace\nManaCost:5 G\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
     "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddPower$ X | AddToughness$ X\n"
     "SVar:X:Count$ValidSideboard Card.namedCardboard Carapace\n"},
    {"plumb_the_forbidden",
     "Name:Plumb the Forbidden\nManaCost:1 B\nTypes:Instant\n"
     "T:Mode$ SpellCast | ValidCard$ Card.Self | Execute$ TrigCopy | CheckSVar$ CastSA>Count$xPaid\n"
     "SVar:TrigCopy:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | Amount$ X\n"
     "A:SP$ Draw | Cost$ 1 B Sac<X/Creature> | SubAbility$ DBLoseLife\n"
     "SVar:DBLoseLife:DB$ LoseLife | LifeAmount$ 1\nSVar:X:Count$xPaid\n"},
};

/// Player 0 has two Carapaces in the sideboard, player 1 has four.
std::string makeDeck(int spareCarapaces)
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Cardboard Carapace", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Plumb the Forbidden", "main");
    }
    for (int i = 0; i < spareCarapaces; ++i) {
        deck.addCard("Cardboard Carapace", "side");
    }
    return deck.writeToString_Native().toStdString();
}

class T8748SideboardCountTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 20,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck(i == 0 ? 2 : 4));
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *move(Server_Player *player, const QString &name, const char *from, const char *to)
    {
        const QList<Server_Card *> cards = zone(player, from)->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() != name) {
                continue;
            }
            const QList<Server_Card *> before = zone(player, to)->getCards();
            CardToMove toMove;
            // Hidden zones are addressed by position.
            const bool byPosition = qstrcmp(from, ZoneNames::DECK) == 0 || qstrcmp(from, ZoneNames::SIDEBOARD) == 0;
            toMove.set_card_id(byPosition ? i : cards[i]->getId());
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, zone(player, from), {&toMove}, zone(player, to), 0, 0), Response::RespOk);
            for (Server_Card *moved : zone(player, to)->getCards()) {
                if (!before.contains(moved)) {
                    return moved;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Server_Card *put(Server_Player *player, const QString &name)
    {
        const bool inHand = [&] {
            for (const Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
                if (card->getName() == name) {
                    return true;
                }
            }
            return false;
        }();
        return move(player, name, inHand ? ZoneNames::HAND : ZoneNames::DECK, ZoneNames::TABLE);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Two bears on the battlefield and Plumb the Forbidden cast with {1}{B} floating, its cost asked for.
    Server_Card *castPlumb()
    {
        put(players[0], "Test Bear");
        put(players[0], "Test Bear");
        const bool inHand = [&] {
            for (const Server_Card *card : zone(players[0], ZoneNames::HAND)->getCards()) {
                if (card->getName() == QLatin1String("Plumb the Forbidden")) {
                    return true;
                }
            }
            return false;
        }();
        if (!inHand) {
            move(players[0], "Plumb the Forbidden", ZoneNames::DECK, ZoneNames::HAND);
        }
        Server_Card *spell = move(players[0], "Plumb the Forbidden", ZoneNames::HAND, ZoneNames::STACK);
        for (Server_Counter *counter : players[0]->getCounters()) {
            if (counter->getName() == QLatin1String("b")) {
                counter->setCount(2);
            }
        }
        GameCommand command;
        command.MutableExtension(Command_PayCost::ext)->set_card_id(spell->getId());
        EXPECT_EQ(send(players[0], command), Response::RespOk);
        return spell;
    }

    Response::ResponseCode answer(std::initializer_list<unsigned> options)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending ? pending->promptId : 0);
        for (unsigned option : options) {
            cmd->add_option(option);
        }
        return send(players[0], command);
    }

    QList<Server_Card *> offers()
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    int bears()
    {
        int count = 0;
        for (const Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
            count += card->getName() == QLatin1String("Test Bear");
        }
        return count;
    }

    static void attachTo(Server_Card *aura, Server_Card *host)
    {
        Command_AttachCard attach;
        attach.set_start_zone(ZoneNames::TABLE);
        attach.set_card_id(aura->getId());
        attach.set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        attach.set_target_zone(ZoneNames::TABLE);
        attach.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(aura->getZone()->getPlayer()->cmdAttachCard(attach, rc, ges), Response::RespOk);
    }
};

} // namespace

TEST_F(T8748SideboardCountTest, CarapaceCountsItsControllersSideboardOnly)
{
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *carapace = put(players[0], "Cardboard Carapace");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(carapace, nullptr);
    attachTo(carapace, bear);
    GameEventStorage ges;
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QStringLiteral("4/4"));
    // The count follows the sideboard: one copy brought into the game leaves one.
    ASSERT_NE(move(players[0], "Cardboard Carapace", ZoneNames::SIDEBOARD, ZoneNames::HAND), nullptr);
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QStringLiteral("3/3"));
}

TEST_F(T8748SideboardCountTest, PlumbCopiesItselfOncePerCreatureSacrificed)
{
    Server_Card *spell = castPlumb();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.min, 0);
    EXPECT_TRUE(offers().isEmpty()) << "nothing triggers before the cost is paid";
    ASSERT_EQ(answer({0, 1}), Response::RespOk);
    EXPECT_EQ(bears(), 0);
    EXPECT_EQ(spell->getXPaid(), 2);
    ASSERT_EQ(offers().size(), 1);
    GameCommand resolve;
    resolve.MutableExtension(Command_ResolveCard::ext)->set_card_id(offers().first()->getId());
    ASSERT_EQ(send(players[0], resolve), Response::RespOk);
    int copies = 0;
    for (const Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        copies += card != spell && card->getDestroyOnZoneChange() && !card->isOfferedTrigger();
    }
    EXPECT_EQ(copies, 2);
}

TEST_F(T8748SideboardCountTest, PlumbWithNothingSacrificedDoesNotTrigger)
{
    Server_Card *spell = castPlumb();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer({}), Response::RespOk);
    EXPECT_EQ(spell->getXPaid(), 0);
    EXPECT_EQ(bears(), 2);
    EXPECT_TRUE(offers().isEmpty());
}

TEST_F(T8748SideboardCountTest, UndoingPlumbsPaymentTakesBackTheSacrificeAndTheTrigger)
{
    Server_Card *spell = castPlumb();
    ASSERT_EQ(answer({0}), Response::RespOk);
    ASSERT_EQ(offers().size(), 1);
    GameCommand undo;
    undo.MutableExtension(Command_UndoMana::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(spell->getXPaid(), -1);
    EXPECT_EQ(bears(), 2);
    EXPECT_TRUE(offers().isEmpty());
}
