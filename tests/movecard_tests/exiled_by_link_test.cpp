/** @file exiled_by_link_test.cpp
 *  @brief EXILED-BY: a card in exile held by a permanent (exiled until the host leaves, or exiled with it) reports that
 *         permanent in ServerInfo_Card (exiled_by_*) and the link clears once the host leaves the battlefield.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_exile_by.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QCoreApplication>
#include <QEvent>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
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
    {"jailer",
     "Name:Test Jailer\nManaCost:1 W\nTypes:Creature Human\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigExile\n"
     "SVar:TrigExile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature.OppCtrl\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ TrigReturn\n"
     "SVar:TrigReturn:DB$ ChangeZone | Defined$ ExiledWith | Origin$ Exile | Destination$ Battlefield\n"},
    {"sweeper",
     "Name:Test Sweeper\nManaCost:3 W\nTypes:Creature Cleric\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigSweep\n"
     "SVar:TrigSweep:DB$ ChangeZoneAll | ChangeType$ Creature.OppCtrl | Origin$ Battlefield | "
     "Destination$ Exile | Duration$ UntilHostLeavesPlay\n"},
    {"blink",
     "Name:Test Blink\nManaCost:2 W\nTypes:Instant\n"
     "A:SP$ ChangeZoneAll | Origin$ Battlefield | Destination$ Exile | ChangeType$ Creature | SubAbility$ DBDelay\n"
     "SVar:DBDelay:DB$ DelayedTrigger | Mode$ Phase | Phase$ End Of Turn | Execute$ TrigReturn\n"
     "SVar:TrigReturn:DB$ ChangeZone | Defined$ ExiledWith | Origin$ Exile | Destination$ Battlefield\n"},
    {"copier", "Name:Test Copier\nManaCost:1 U\nTypes:Sorcery\nA:SP$ CopyPermanent | ValidTgts$ Creature\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Jailer", "main");
        deck.addCard("Test Blink", "main");
        deck.addCard("Test Sweeper", "main");
        deck.addCard("Test Copier", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ExiledByLinkTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    void startGame()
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
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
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
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Casts @p spell at @p target: puts it on the stack with an arrow and resolves it through processGameCommand
    /// so what the resolve puts onto the battlefield gets its triggers offered, as for a command from a client.
    Response::ResponseCode castAt(Server_Player *caster, const QString &spell, Server_Card *target)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        (void)arrow(caster, onStack, target); // an arrow to a face-down card is refused: the resolve then has no target
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(onStack->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return caster->processGameCommand(command, rc, ges);
    }

    /// Enters a card from hand onto the battlefield by a move, as a client would, and returns it.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return player->getZones().value(ZoneNames::TABLE)->getCard(card->getId());
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    /// Enters a Jailer and resolves its exile at @p target. Returns the Jailer.
    Server_Card *jail(Server_Card *target)
    {
        Server_Card *jailer = enter(players[0], "Test Jailer");
        Server_Card *offer = offerOn(players[0]);
        EXPECT_NE(offer, nullptr);
        if (!offer) {
            return jailer;
        }
        EXPECT_EQ(arrow(players[0], offer, target), Response::RespOk);
        EXPECT_EQ(resolve(players[0], offer), Response::RespOk);
        return jailer;
    }

    static void die(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(ZoneNames::TABLE);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(ZoneNames::GRAVE);
        move->set_x(0);
        move->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    /// What every command ends with (a test driving cmdResolveCard directly skips it).
    void settle()
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
    }

    int count(int player, const char *zone) const
    {
        return players[player]->getZones().value(zone)->getCards().size();
    }
};

} // namespace

/// What the client is told about @p card.
static ServerInfo_Card infoOf(Server_Card *card, bool reveal = false)
{
    ServerInfo_Card info;
    card->getInfo(&info, reveal);
    return info;
}

TEST_F(ExiledByLinkTest, AnUntilLeavesExileNamesTheHostAndClearsWhenItLeaves)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    const int bearId = bear->getId();
    Server_Card *sweeper = enter(players[0], "Test Sweeper");
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    settle();
    ASSERT_EQ(count(1, ZoneNames::EXILE), 1);
    Server_Card *exiled = players[1]->getZones().value(ZoneNames::EXILE)->getCard(bearId);
    ASSERT_NE(exiled, nullptr);

    ServerInfo_Card info = infoOf(exiled);
    EXPECT_EQ(info.exiled_by_player_id(), 0);
    EXPECT_EQ(info.exiled_by_card_id(), sweeper->getId());
    EXPECT_TRUE(info.exiled_until_leaves());
    // The change was announced as an attribute event: the card remembers what clients were told.
    EXPECT_EQ(exiled->getExiledByReported(), QStringLiteral("0:%1:1").arg(sweeper->getId()));
    // A card that is not in exile reports no link.
    EXPECT_FALSE(infoOf(sweeper).has_exiled_by_card_id());

    // A face-down exiled card keeps the public link but not its identity.
    exiled->setFaceDown(true);
    info = infoOf(exiled);
    EXPECT_TRUE(info.face_down());
    EXPECT_TRUE(info.name().empty());
    EXPECT_EQ(info.exiled_by_card_id(), sweeper->getId());
    exiled->setFaceDown(false);

    // The host leaving ends the link; the card returns (it is a new object, so it is no longer in exile).
    die(players[0], sweeper);
    offer = offerOn(players[0]);
    if (offer) {
        EXPECT_EQ(resolve(players[0], offer), Response::RespOk);
    }
    EXPECT_EQ(count(1, ZoneNames::EXILE), 0);
    EXPECT_EQ(count(1, ZoneNames::TABLE), 1);
}

TEST_F(ExiledByLinkTest, AnExiledWithLinkNamesTheHostAndClearsWhenItLeavesAsTheCardStaysExiled)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    const int bearId = bear->getId();
    Server_Card *jailer = jail(bear);
    settle();
    ASSERT_EQ(count(1, ZoneNames::EXILE), 1);
    Server_Card *exiled = players[1]->getZones().value(ZoneNames::EXILE)->getCard(bearId);
    ASSERT_NE(exiled, nullptr);

    ServerInfo_Card info = infoOf(exiled);
    EXPECT_EQ(info.exiled_by_player_id(), 0);
    EXPECT_EQ(info.exiled_by_card_id(), jailer->getId());
    EXPECT_FALSE(info.exiled_until_leaves());
    EXPECT_EQ(exiled->getExiledByReported(), QStringLiteral("0:%1:0").arg(jailer->getId()));

    // Pulling the card out of exile by hand forgets what clients were told; a card in exile whose host has gone
    // (here: the link is dropped by exiling the host without the return trigger resolving) reports nothing.
    die(players[0], jailer);
    info = infoOf(exiled);
    EXPECT_FALSE(info.has_exiled_by_card_id());
    EXPECT_TRUE(exiled->getExiledByReported().isEmpty());
}

TEST_F(ExiledByLinkTest, AConcedingHostIsDeletedWithoutReadingFreedMemory)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    const int bearId = bear->getId();
    ASSERT_NE(jail(bear), nullptr);
    settle();
    ASSERT_EQ(count(1, ZoneNames::EXILE), 1);
    Server_Card *exiled = players[1]->getZones().value(ZoneNames::EXILE)->getCard(bearId);
    ASSERT_NE(exiled, nullptr);

    // clearZones deletes the host and recomputeStatics runs exileby::sync right after: it must look the host up,
    // not touch the deleted pointer.
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdConcede(Command_Concede(), rc, ges), Response::RespOk);
    game->recomputeStatics(ges);
    const ServerInfo_Card info = infoOf(exiled);
    EXPECT_FALSE(info.has_exiled_by_card_id());
    EXPECT_TRUE(exiled->getExiledByReported().isEmpty());
}

TEST_F(ExiledByLinkTest, ADeceasedTokenHostLeavesTheExiledCardWithoutALink)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    const int bearId = bear->getId();
    Server_Card *jailer = put(players[0], "Test Jailer", ZoneNames::TABLE);
    ASSERT_NE(jailer, nullptr);
    ASSERT_EQ(castAt(players[0], "Test Copier", jailer), Response::RespOk);
    settle();
    Server_Card *host = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (card != jailer) {
            host = card;
        }
    }
    ASSERT_NE(host, nullptr) << "the token copy of the Jailer";
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(arrow(players[0], offer, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    settle();
    ASSERT_EQ(count(1, ZoneNames::EXILE), 1);
    Server_Card *exiled = players[1]->getZones().value(ZoneNames::EXILE)->getCard(bearId);
    ASSERT_NE(exiled, nullptr);
    EXPECT_EQ(infoOf(exiled).exiled_by_card_id(), host->getId());

    // The token host ceases to exist; the exiled card stays in exile and every later recompute/read must not
    // dereference the deleted token.
    die(players[0], host);
    settle();
    GameEventStorage ges;
    game->recomputeStatics(ges);
    const ServerInfo_Card info = infoOf(exiled);
    EXPECT_FALSE(info.has_exiled_by_card_id());
    EXPECT_TRUE(exiled->getExiledByReported().isEmpty());
}

// #4660: the host token dies while its trigger waits on the stack. The record the trigger then makes must still name
// the host by its serial, so a card made later (possibly at the freed address) is never taken for the exiler.
TEST_F(ExiledByLinkTest, AHostTokenThatDiesBeforeItsTriggerResolvesIsRecordedBySerial)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    const int bearId = bear->getId();
    Server_Card *jailer = put(players[0], "Test Jailer", ZoneNames::TABLE);
    ASSERT_NE(jailer, nullptr);
    ASSERT_EQ(castAt(players[0], "Test Copier", jailer), Response::RespOk);
    settle();
    Server_Card *host = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (card != jailer) {
            host = card;
        }
    }
    ASSERT_NE(host, nullptr) << "the token copy of the Jailer";
    const quintptr hostSerial = host->getSerial();
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(arrow(players[0], offer, bear), Response::RespOk);

    die(players[0], host); // the token is gone while its trigger is still on the stack
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    settle();
    ASSERT_EQ(count(1, ZoneNames::EXILE), 1);

    int records = 0;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        if (entry.exileLink || entry.exiledWith) {
            ++records;
            EXPECT_EQ(entry.sourceSerial, hostSerial) << "the record names the dead host by serial";
        }
    }
    EXPECT_EQ(records, 1);
    Server_Card *exiled = players[1]->getZones().value(ZoneNames::EXILE)->getCard(bearId);
    ASSERT_NE(exiled, nullptr);
    // Another token enters (it may take the freed address): it is not the exiler.
    ASSERT_EQ(castAt(players[0], "Test Copier", jailer), Response::RespOk);
    settle();
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        for (const EffectStatic &entry : game->getEffectStatics()) {
            if (entry.exileLink || entry.exiledWith) {
                EXPECT_FALSE(serverrules::isEffectSource(entry, card));
            }
        }
    }
    EXPECT_FALSE(infoOf(exiled).has_exiled_by_card_id());
}
