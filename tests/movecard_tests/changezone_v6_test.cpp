/** @file changezone_v6_test.cpp
 *  @brief CHANGEZONE-V6: `TargetsWithDefinedController$` and the trigger / parent-target forms of `DefinedPlayer$` on
 * ChangeZone, with the real Krosan Reclamation and Aphetto Vulture scripts: the support check, the move into the named
 * player's library, and the refusal of a target in anyone else's zone.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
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
    int calls = 0; ///< how often something drew a number (a shuffle draws one per card)
    unsigned int rand(int min, int) override
    {
        ++calls;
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
    {"zombie", "Name:Test Zombie\nManaCost:1 B\nTypes:Creature Zombie\nPT:1/1\n"},
};

/// The real script, read from the Forge cardsfolder (skipped when FORGE_CARDSFOLDER is not set).
QString realScript(const QString &relative)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    QFile file(folder + QLatin1Char('/') + relative);
    return !folder.isEmpty() && file.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(file.readAll())
                                                                                 : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Krosan Reclamation", "Aphetto Vulture", "Test Bear", "Test Zombie", "Rite of Renewal"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangeZoneV6Test : public ::testing::Test
{
protected:
    QString krosan;
    QString vulture;
    QString rite;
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
        krosan = realScript(QStringLiteral("k/krosan_reclamation.txt"));
        vulture = realScript(QStringLiteral("a/aphetto_vulture.txt"));
        rite = realScript(QStringLiteral("r/rite_of_renewal.txt"));
        if (!krosan.isEmpty()) {
            server.library.addScript(QStringLiteral("krosan_reclamation"), krosan);
        }
        if (!vulture.isEmpty()) {
            server.library.addScript(QStringLiteral("aphetto_vulture"), vulture);
        }
        if (!rite.isEmpty()) {
            server.library.addScript(QStringLiteral("rite_of_renewal"), rite);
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
        keepAllOpeningHands(game);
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

    static Response::ResponseCode
    arrowToPlayer(Server_Player *player, const Server_Card *spell, const Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Casts @p spell at @p target: puts it on the stack with an arrow and resolves it.
    Response::ResponseCode castAt(Server_Player *caster, const QString &spell, Server_Card *target)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        (void)arrow(caster, onStack, target); // an arrow to a face-down card is refused: the resolve then has no target
        return resolve(caster, onStack);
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
};

} // namespace

TEST_F(ChangeZoneV6Test, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    // The key and the forms are read by the link check; whether the chain has the named player is the chain's check.
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ValidTgts$ "
                                              "Creature | TargetsWithDefinedController$ TriggeredCardController")),
        QStringList{});
    // ParentTarget: the chain's check needs an earlier targeted link (checkChain).
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ValidTgts$ "
                                              "Card | TargetsWithDefinedController$ ParentTarget")),
        QStringList{});
    // The opponents of a named player are read too (automated by #1741).
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | "
                                                    "ValidTgts$ Card | TargetsWithDefinedController$ Player.OpponentOf "
                                                    "TriggeredPlayer")),
              QStringList{});
    // A form the server does not read stays manual.
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | "
                                              "ValidTgts$ Card | TargetsWithDefinedController$ Player.NoSuchProperty"))
            .isEmpty());
    // The real cards: automated, and refused when the chain has no such player (a spell has no trigger record).
    if (vulture.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER";
    }
    for (const char *name : {"Aphetto Vulture", "Rite of Renewal"}) {
        const auto lookup = server.library.find(QString::fromLatin1(name));
        ASSERT_TRUE(lookup) << name;
        for (const rules::AbilitySupport &ability : rules::checkSupport(lookup.script->faces[lookup.face]).abilities) {
            EXPECT_TRUE(ability.supported) << name << ": " << ability.reasons.join(',').toStdString();
        }
    }
    server.library.addScript(
        QStringLiteral("nochain"),
        "Name:Test No Chain\nManaCost:1\nTypes:Sorcery\n"
        "A:SP$ TargetOnly | ValidTgts$ Player | SubAbility$ DBMove\n"
        "SVar:DBMove:DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ValidTgts$ Creature | "
        "TargetsWithDefinedController$ TriggeredCardController\n");
    const auto lookup = server.library.find(QStringLiteral("Test No Chain"));
    ASSERT_TRUE(lookup);
    EXPECT_FALSE(rules::checkSupport(lookup.script->faces[lookup.face]).abilities.first().supported);
}

TEST_F(ChangeZoneV6Test, AphettoVultureRefusesAZombieInAnotherGraveyard)
{
    startGame();
    if (vulture.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER";
    }
    Server_Player *p = players[0];
    Server_Card *zombie = put(p, QStringLiteral("Test Zombie"), ZoneNames::GRAVE);
    Server_Card *other = put(players[1], QStringLiteral("Test Zombie"), ZoneNames::GRAVE);
    Server_Card *bird = enter(p, QStringLiteral("Aphetto Vulture"));
    ASSERT_TRUE(zombie && other && bird);
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(p->getPlayerId());
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(bird->getId());
        cmd->set_target_player_id(p->getPlayerId());
        cmd->set_target_zone(ZoneNames::GRAVE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(p->processGameCommand(command, rc, ges), Response::RespOk); // it dies
    }
    Server_Card *offer = offerOn(p);
    ASSERT_NE(offer, nullptr);

    // The opponent's zombie is not in the dying creature's controller's graveyard.
    ASSERT_EQ(arrow(p, offer, other), Response::RespOk);
    (void)resolve(p, offer);
    EXPECT_NE(offerOn(p), nullptr) << "refused: the trigger stays on the stack";
    EXPECT_EQ(zombie->getZone()->getName(), QString(ZoneNames::GRAVE)) << "the zombie stays in the graveyard";
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::GRAVE)->getCards().size(), 1);
}

TEST_F(ChangeZoneV6Test, RiteOfRenewalDropsATargetOutsideTheNamedPlayersGraveyard)
{
    startGame();
    if (rite.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER";
    }
    Server_Player *p = players[0];
    Server_Card *mine = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    Server_Card *other = put(players[1], QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    Server_Card *spell = put(p, QStringLiteral("Rite of Renewal"), ZoneNames::STACK);
    ASSERT_TRUE(mine && other && spell);
    ASSERT_EQ(arrow(p, spell, mine), Response::RespOk);
    ASSERT_EQ(arrowToPlayer(p, spell, p), Response::RespOk);
    ASSERT_EQ(arrow(p, spell, other), Response::RespOk);
    const auto resolveOnce = [&]() {
        QStringList droppedNotices;
        const auto collect = [&](const GameEventStorage &ges) {
            for (const auto *item : ges.getGameEventList()) {
                const GameEvent &event = item->getGameEvent();
                if (!event.HasExtension(Event_GameLogNotice::ext)) {
                    continue;
                }
                const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::CARD_PARTIALLY_RESOLVED) {
                    droppedNotices.append(QString::fromStdString(notice.reason()));
                }
            }
        };
        GameEventStorage ges;
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        EXPECT_EQ(p->cmdResolveCard(cmd, rc, ges), Response::RespOk);
        collect(ges);
        // The first link's range is 0 to 2, so the resolve asks which arrow is its target; the drawn order puts the
        // own-graveyard Bear first. The TargetOnly link then asks for its player, and A is listed first.
        for (const char *expected : {"ChangeZone", "TargetOnly"}) {
            const PendingResolve *pending = game->getPendingResolve();
            EXPECT_NE(pending, nullptr) << expected;
            if (!pending) {
                return droppedNotices;
            }
            EXPECT_TRUE(pending->spec.text.contains(QString::fromLatin1(expected)))
                << pending->spec.text.toStdString();
            Command_PromptResponse reply;
            reply.set_prompt_id(pending->promptId);
            reply.add_option(0);
            ResponseContainer answerRc(0);
            GameEventStorage answerGes;
            EXPECT_EQ(p->cmdPromptResponse(reply, answerRc, answerGes), Response::RespOk);
            collect(answerGes);
        }
        EXPECT_EQ(game->getPendingResolve(), nullptr);
        return droppedNotices;
    };
    QStringList dropped = resolveOnce();
    EXPECT_EQ(mine->getZone()->getName(), QString(ZoneNames::HAND)) << "the legal own-graveyard target returns";
    EXPECT_EQ(other->getZone()->getName(), QString(ZoneNames::GRAVE))
        << "the mismatched card target is dropped, not moved";
    ASSERT_EQ(dropped.size(), 1);
    EXPECT_TRUE(dropped.first().contains(QStringLiteral("Test Bear")))
        << "the notice names the skipped card: " << dropped.first().toStdString();

    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(mine->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(other->getZone()->getName(), QString(ZoneNames::GRAVE));
    dropped = resolveOnce();
    EXPECT_EQ(mine->getZone()->getName(), QString(ZoneNames::HAND)) << "redo returns it again";
    EXPECT_EQ(other->getZone()->getName(), QString(ZoneNames::GRAVE)) << "and still leaves the other one alone";
    EXPECT_EQ(dropped.size(), 1);
}

TEST_F(ChangeZoneV6Test, AphettoVultureReturnsItsControllersZombieToTheTopOfTheirLibrary)
{
    startGame();
    if (vulture.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER";
    }
    Server_Player *p = players[0];
    Server_Card *zombie = put(p, QStringLiteral("Test Zombie"), ZoneNames::GRAVE);
    Server_Card *other = put(players[1], QStringLiteral("Test Zombie"), ZoneNames::GRAVE);
    Server_Card *bird = enter(p, QStringLiteral("Aphetto Vulture"));
    ASSERT_TRUE(zombie && other && bird);
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(p->getPlayerId());
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(bird->getId());
        cmd->set_target_player_id(p->getPlayerId());
        cmd->set_target_zone(ZoneNames::GRAVE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(p->processGameCommand(command, rc, ges), Response::RespOk); // it dies
    }
    Server_Card *offer = offerOn(p);
    ASSERT_NE(offer, nullptr);

    ASSERT_EQ(arrow(p, offer, zombie), Response::RespOk);
    ASSERT_EQ(resolve(p, offer), Response::RespOk);
    Server_CardZone *library = p->getZones().value(ZoneNames::DECK);
    ASSERT_FALSE(library->getCards().isEmpty());
    EXPECT_EQ(library->getCards().first()->getName(), QLatin1String("Test Zombie")) << "on top of the library";
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::GRAVE)->getCards().size(), 1)
        << "the other graveyard is untouched";
}
