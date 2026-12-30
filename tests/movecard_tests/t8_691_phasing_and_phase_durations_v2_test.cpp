/** @file t8_691_phasing_and_phase_durations_v2_test.cpp
 *  @brief "Phases out until this leaves": WontPhaseInNormal$, PhaseInOrOut$ on remembered cards and ForgetOnPhasedIn$.
 * Real Forge scripts need FORGE_CARDSFOLDER.
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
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

/// The real script of @p file ("d/devoted_druid.txt"), or an empty string.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const std::pair<const char *, const char *> kRealScripts[] = {
    {"o/oubliette.txt", "oubliette"},
    {"o/out_of_time.txt", "outoftime"},
    {"t/the_moment.txt", "themoment"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Oubliette", "main");
    deck.addCard("Out of Time", "main");
    deck.addCard("The Moment", "main");
    deck.addCard("Test Watcher", "main");
    deck.addCard("Test Flicker", "main");
    deck.addCard("Test Aura", "main");
    deck.addCard("Test Smite", "main");
    deck.addCard("Test Blade", "main");
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8691Test : public ::testing::Test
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
        if (realScript("o/oubliette.txt").isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        rng = &testRng;
        server.library.addScript("bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n");
        server.library.addScript("watcher",
                                 "Name:Test Watcher\nManaCost:1\nTypes:Creature Watcher\nPT:1/1\n"
                                 "T:Mode$ Taps | ValidCard$ Creature | TriggerZones$ Battlefield | Execute$ TrigLife | "
                                 "TriggerDescription$ Whenever a creature becomes tapped, you gain 1 life.\n"
                                 "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n");
        server.library.addScript("flicker", "Name:Test Flicker\nManaCost:1\nTypes:Instant\n"
                                            "A:SP$ ChangeZone | Cost$ 1 | ValidTgts$ Permanent | Origin$ Battlefield | "
                                            "Destination$ Exile | RememberChanged$ True | SubAbility$ DBReturn\n"
                                            "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | "
                                            "Destination$ Battlefield | SubAbility$ DBCleanup\n"
                                            "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n");
        server.library.addScript("smite",
                                 "Name:Test Smite\nManaCost:B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Permanent\n");
        server.library.addScript("aura", "Name:Test Aura\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\n");
        server.library.addScript("blade", "Name:Test Blade\nManaCost:1\nTypes:Artifact Equipment\nK:Equip:1\n");
        for (const auto &[file, name] : kRealScripts) {
            server.library.addScript(name, realScript(file));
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
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *moved : to->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(spell->getZone()->getName().toStdString());
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Resolves @p card as a whole game command, so the triggers it causes are offered at its end.
    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        ResponseContainer rc(0);
        const Response::ResponseCode code = player->processGameCommand(cmd, rc, ges);
        return code;
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    Server_Card *holdWithOubliette(Server_Card *target);

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

Response::ResponseCode
setAttr(Server_Player *player, int cardId, CardAttribute attr, const char *value, GameEventStorage &ges)
{
    Command_SetCardAttr cmd;
    cmd.set_zone(ZoneNames::TABLE);
    cmd.set_card_id(cardId);
    cmd.set_attribute(attr);
    cmd.set_attr_value(value);
    ResponseContainer rc(0);
    return player->cmdSetCardAttr(cmd, rc, ges);
}

Response::ResponseCode setAttr(Server_Player *player, int cardId, CardAttribute attr, const char *value)
{
    GameEventStorage ges;
    return setAttr(player, cardId, attr, value, ges);
}

Response::ResponseCode command(Server_Player *player, GameCommand &cmd)
{
    ResponseContainer rc(0);
    GameEventStorage ges;
    passAsJudge(cmd, ges);
    return player->processGameCommand(cmd, rc, ges);
}

Response::ResponseCode nextTurnOf(Server_Player *player)
{
    GameCommand cmd;
    cmd.MutableExtension(Command_NextTurn::ext);
    return command(player, cmd);
}

/// The owner moves their permanent from the battlefield to their graveyard by hand.
Response::ResponseCode bury(Server_Player *player, const Server_Card *card)
{
    GameCommand cmd;
    auto *move = cmd.MutableExtension(Command_MoveCard::ext);
    move->set_start_player_id(player->getPlayerId());
    move->set_start_zone(ZoneNames::TABLE);
    move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
    move->set_target_player_id(player->getPlayerId());
    move->set_target_zone(ZoneNames::GRAVE);
    move->set_x(0);
    move->set_y(0);
    return command(player, cmd);
}

Server_Card *offeredTrigger(Server_Player *player)
{
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            return card;
        }
    }
    return nullptr;
}

/// Oubliette cast by players[0] and aimed at @p target; returns it once its trigger has resolved.
Server_Card *T8691Test::holdWithOubliette(Server_Card *target)
{
    Server_Card *oubliette = put(players[0], "Oubliette", ZoneNames::STACK);
    GameEventStorage cast;
    EXPECT_EQ(resolve(players[0], oubliette, cast), Response::RespOk);
    Server_Card *trigger = offeredTrigger(players[0]);
    EXPECT_NE(trigger, nullptr);
    if (!trigger) {
        return oubliette;
    }
    EXPECT_EQ(arrow(players[0], trigger, target), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    return oubliette;
}

TEST(T8691Support, RealCardsLoadWithoutReasons)
{
    for (const char *file : {"o/oubliette.txt", "o/out_of_time.txt", "t/the_moment.txt"}) {
        const QString text = realScript(file);
        if (text.isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        const rules::CardScript script = rules::CardScript::parse(text);
        ASSERT_FALSE(script.faces.isEmpty()) << file;
        const auto support = rules::checkSupport(script.faces.first());
        EXPECT_FALSE(support.vetoed) << file;
        QStringList reasons = support.vetoReasons;
        for (const auto &ability : support.abilities) {
            reasons += ability.reasons;
        }
        EXPECT_TRUE(reasons.isEmpty()) << file << ": " << reasons.join(", ").toStdString();
    }
}

TEST_F(T8691Test, RealOubliettePhasesOutUntilItLeaves)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *oubliette = put(players[0], "Oubliette", ZoneNames::STACK);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], oubliette, cast), Response::RespOk) << refusalOf(cast).toStdString();
    Server_Card *trigger = offeredTrigger(players[0]);
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(arrow(players[0], trigger, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_TRUE(bear->getPhasedOut());
    ASSERT_EQ(game->getEffectStatics().size(), 1);

    // It doesn't phase in at its controller's untap step.
    ASSERT_EQ(nextTurnOf(players[0]), Response::RespOk);
    EXPECT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    EXPECT_TRUE(bear->getPhasedOut());

    ASSERT_EQ(bury(players[0], oubliette), Response::RespOk);
    EXPECT_FALSE(bear->getPhasedOut());
    EXPECT_TRUE(bear->getTapped());
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(T8691Test, TakingTheOublietteTriggerBackPhasesTheCreatureIn)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *oubliette = put(players[0], "Oubliette", ZoneNames::STACK);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], oubliette, cast), Response::RespOk);
    Server_Card *trigger = offeredTrigger(players[0]);
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(arrow(players[0], trigger, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(bear->getPhasedOut());
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    // Nothing is left holding it: phased out again by hand, it phases in as usual.
    ASSERT_EQ(setAttr(players[1], bear->getId(), AttrPhasedOut, "1"), Response::RespOk);
    ASSERT_EQ(nextTurnOf(players[0]), Response::RespOk);
    EXPECT_FALSE(bear->getPhasedOut());
}

TEST_F(T8691Test, PhasedInByHandTheEffectForgetsIt)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *oubliette = put(players[0], "Oubliette", ZoneNames::STACK);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], oubliette, cast), Response::RespOk);
    Server_Card *trigger = offeredTrigger(players[0]);
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(arrow(players[0], trigger, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    // By hand, as whole game commands: in, then out again.
    for (const char *value : {"0", "1"}) {
        GameCommand toggle;
        auto *attr = toggle.MutableExtension(Command_SetCardAttr::ext);
        attr->set_zone(ZoneNames::TABLE);
        attr->set_card_id(bear->getId());
        attr->set_attribute(AttrPhasedOut);
        attr->set_attr_value(value);
        ASSERT_EQ(command(players[1], toggle), Response::RespOk);
    }
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    ASSERT_EQ(bury(players[0], oubliette), Response::RespOk);
    EXPECT_TRUE(bear->getPhasedOut()) << "it phased in once, so Oubliette no longer brings it back";
    EXPECT_FALSE(bear->getTapped());
}

TEST_F(T8691Test, RealOutOfTimePhasesOutEveryCreatureUntilItLeaves)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Out of Time", ZoneNames::STACK);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], spell, cast), Response::RespOk) << refusalOf(cast).toStdString();
    Server_Card *trigger = offeredTrigger(players[0]);
    ASSERT_NE(trigger, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(mine->getPhasedOut());
    EXPECT_TRUE(theirs->getPhasedOut());
    ASSERT_EQ(nextTurnOf(players[0]), Response::RespOk);
    EXPECT_TRUE(theirs->getPhasedOut());
    ASSERT_EQ(bury(players[0], spell), Response::RespOk);
    EXPECT_FALSE(mine->getPhasedOut());
    EXPECT_FALSE(theirs->getPhasedOut());
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(T8691Test, OutOfTimeGetsATimeCounterForEachCreaturePhasedOut)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Out of Time", ZoneNames::STACK);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], spell, cast), Response::RespOk) << refusalOf(cast).toStdString();
    Server_Card *trigger = offeredTrigger(players[0]);
    ASSERT_NE(trigger, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(spell->getCounter(spell->counterIdForType(QStringLiteral("TIME"))), 3);
}

TEST_F(T8691Test, AttachedCardsPhaseOutAndInWithTheHost)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[1], "Test Aura", ZoneNames::TABLE);
    Server_Card *blade = put(players[1], "Test Blade", ZoneNames::TABLE);
    for (Server_Card *attachment : {aura, blade}) {
        Command_AttachCard attach;
        attach.set_start_zone(ZoneNames::TABLE);
        attach.set_card_id(attachment->getId());
        attach.set_target_player_id(players[1]->getPlayerId());
        attach.set_target_zone(ZoneNames::TABLE);
        attach.set_target_card_id(bear->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[1]->cmdAttachCard(attach, rc, ges), Response::RespOk);
    }
    ASSERT_EQ(aura->getParentCard(), bear);
    Server_Card *oubliette = holdWithOubliette(bear);
    EXPECT_TRUE(bear->getPhasedOut());
    EXPECT_TRUE(aura->getPhasedOut());
    EXPECT_TRUE(blade->getPhasedOut());
    ASSERT_EQ(bury(players[0], oubliette), Response::RespOk);
    EXPECT_FALSE(bear->getPhasedOut());
    EXPECT_FALSE(aura->getPhasedOut());
    EXPECT_FALSE(blade->getPhasedOut());
    EXPECT_TRUE(bear->getTapped());
    EXPECT_FALSE(aura->getTapped());
    EXPECT_FALSE(blade->getTapped());
    EXPECT_EQ(aura->getParentCard(), bear);
}

TEST_F(T8691Test, UndoingTheResolveThatBroughtItBackPhasesItOutAgain)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *oubliette = holdWithOubliette(bear);
    ASSERT_EQ(bury(players[0], oubliette), Response::RespOk);
    ASSERT_FALSE(bear->getPhasedOut());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(bear->getPhasedOut());
    EXPECT_FALSE(bear->getTapped());
}

TEST_F(T8691Test, UndoingThePhaseInPutsTheHoldingEffectBackToo)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *oubliette = holdWithOubliette(bear);
    ASSERT_TRUE(bear->getPhasedOutHeld());
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_EQ(bury(players[0], oubliette), Response::RespOk);
    ASSERT_FALSE(bear->getPhasedOut());
    ASSERT_TRUE(game->getEffectStatics().isEmpty());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    // Phased out again, and still held by the effect that brought it back: both restored together.
    EXPECT_TRUE(bear->getPhasedOut());
    EXPECT_TRUE(bear->getPhasedOutHeld());
    EXPECT_EQ(game->getEffectStatics().size(), 1) << "the effect that held it is back";
    // Forward again: phased in by hand, the restored effect forgets it and ends, as it would have the first time.
    GameCommand phaseIn;
    auto *attr = phaseIn.MutableExtension(Command_SetCardAttr::ext);
    attr->set_zone(ZoneNames::TABLE);
    attr->set_card_id(bear->getId());
    attr->set_attribute(AttrPhasedOut);
    attr->set_attr_value("0");
    ASSERT_EQ(command(players[1], phaseIn), Response::RespOk);
    EXPECT_FALSE(bear->getPhasedOut());
    EXPECT_FALSE(bear->getPhasedOutHeld());
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(T8691Test, TheMomentUntapsAndPhasesOutUntilItLeaves)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *moment = put(players[0], "The Moment", ZoneNames::TABLE);
    ASSERT_EQ(setAttr(players[0], bear->getId(), AttrTapped, "1"), Response::RespOk);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
    cmd->set_card_id(moment->getId());
    cmd->set_ability_index(0);
    cmd->set_pay_cost(false);
    ResponseContainer rc(0);
    GameEventStorage act;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, act), Response::RespOk);
    Server_Card *ability = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        ability = card;
    }
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(arrow(players[0], ability, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_FALSE(bear->getTapped()) << "untapped before it phased out";
    EXPECT_TRUE(bear->getPhasedOut());
    ASSERT_EQ(nextTurnOf(players[0]), Response::RespOk);
    EXPECT_TRUE(bear->getPhasedOut());
    ASSERT_EQ(bury(players[0], moment), Response::RespOk);
    EXPECT_FALSE(bear->getPhasedOut());
    EXPECT_FALSE(bear->getTapped()) << "The Moment's script phases it in untapped";
}

TEST_F(T8691Test, PhasingInTappedRaisesBecomesTapped)
{
    startGame();
    put(players[0], "Test Watcher", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *oubliette = holdWithOubliette(bear);
    ASSERT_TRUE(bear->getPhasedOut());
    ASSERT_EQ(bury(players[0], oubliette), Response::RespOk);
    ASSERT_FALSE(bear->getPhasedOut());
    ASSERT_TRUE(bear->getTapped());
    // CR 701.21a: an untapped creature that phases in tapped becomes tapped; the watcher triggers.
    EXPECT_NE(offeredTrigger(players[0]), nullptr);
}

TEST_F(T8691Test, ATokenCopyLeavingStillPhasesTheCreatureIn)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *oubliette = holdWithOubliette(bear);
    ASSERT_TRUE(bear->getPhasedOut());
    oubliette->setDestroyOnZoneChange(true); // a token copy: it ceases to exist, so no trigger event finds it
    ASSERT_EQ(bury(players[0], oubliette), Response::RespOk);
    EXPECT_FALSE(bear->getPhasedOut());
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(T8691Test, TheSourcesControllerConcedingPhasesTheCreatureIn)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    holdWithOubliette(bear);
    ASSERT_TRUE(bear->getPhasedOut());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdConcede(Command_Concede(), rc, ges), Response::RespOk);
    EXPECT_FALSE(bear->getPhasedOut());
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(T8691Test, ATokenCopyLeavingRaisesBecomesTappedAsTheCreaturePhasesIn)
{
    startGame();
    put(players[2], "Test Watcher", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *oubliette = holdWithOubliette(bear);
    ASSERT_TRUE(bear->getPhasedOut());
    ASSERT_EQ(offeredTrigger(players[2]), nullptr);
    oubliette->setDestroyOnZoneChange(true);
    ASSERT_EQ(bury(players[0], oubliette), Response::RespOk);
    ASSERT_FALSE(bear->getPhasedOut());
    ASSERT_TRUE(bear->getTapped());
    EXPECT_NE(offeredTrigger(players[2]), nullptr) << "CR 701.21a: it became tapped";
}

TEST_F(T8691Test, TheControllerConcedingRaisesBecomesTappedAsTheCreaturePhasesIn)
{
    startGame();
    // Neither is the next active player's, whose untap step would untap the bear again.
    put(players[2], "Test Watcher", ZoneNames::TABLE);
    Server_Card *bear = put(players[2], "Test Bear", ZoneNames::TABLE);
    holdWithOubliette(bear);
    ASSERT_TRUE(bear->getPhasedOut());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdConcede(Command_Concede(), rc, ges), Response::RespOk);
    ASSERT_FALSE(bear->getPhasedOut());
    ASSERT_TRUE(bear->getTapped());
    EXPECT_NE(offeredTrigger(players[2]), nullptr) << "CR 701.21a: it became tapped";
}

TEST_F(T8691Test, TheConcedingControllerNeedNotBeTheActivePlayer)
{
    startGame();
    put(players[2], "Test Watcher", ZoneNames::TABLE);
    Server_Card *bear = put(players[2], "Test Bear", ZoneNames::TABLE);
    holdWithOubliette(bear);
    ASSERT_EQ(nextTurnOf(players[0]), Response::RespOk);
    ASSERT_NE(game->getActivePlayer(), players[0]->getPlayerId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdConcede(Command_Concede(), rc, ges), Response::RespOk);
    ASSERT_FALSE(bear->getPhasedOut());
    ASSERT_TRUE(bear->getTapped());
    EXPECT_NE(offeredTrigger(players[2]), nullptr) << "offered by the concession itself, not by a later command";
}

TEST_F(T8691Test, AWatcherOfTheConcedingPlayerGoesWithThemWithoutHarm)
{
    startGame();
    put(players[0], "Test Watcher", ZoneNames::TABLE);
    put(players[2], "Test Watcher", ZoneNames::TABLE);
    Server_Card *bear = put(players[2], "Test Bear", ZoneNames::TABLE);
    holdWithOubliette(bear);
    ASSERT_EQ(nextTurnOf(players[0]), Response::RespOk);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdConcede(Command_Concede(), rc, ges), Response::RespOk);
    EXPECT_TRUE(bear->getTapped());
    EXPECT_NE(offeredTrigger(players[2]), nullptr);
}

TEST_F(T8691Test, ABlinkedSourceStillPhasesTheCreatureIn)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *oubliette = holdWithOubliette(bear);
    ASSERT_TRUE(bear->getPhasedOut());
    Server_Card *flicker = put(players[0], "Test Flicker", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], flicker, oubliette), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], flicker, ges), Response::RespOk) << refusalOf(ges).toStdString();
    // It left (and came back as a new object), so the effect that held the creature has ended.
    EXPECT_FALSE(bear->getPhasedOut());
}

TEST_F(T8691Test, UndoingAResolveThatPrunedTheSourcelessEffectPutsItBack)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *oubliette = holdWithOubliette(bear);
    ASSERT_TRUE(bear->getPhasedOutHeld());
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    oubliette->setDestroyOnZoneChange(true); // a token copy: it ceases to exist, so no trigger event finds it
    // A resolve takes the token away: the prune ends the effect and phases the bear in as part of that resolve.
    Server_Card *smite = put(players[0], "Test Smite", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], smite, oubliette), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], smite, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_FALSE(bear->getPhasedOut());
    ASSERT_TRUE(game->getEffectStatics().isEmpty());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    // The token the resolve took is not brought back, so the effect that held the bear has no source again. Either way
    // the bear is never left phased out with nothing to bring it back: it is held exactly while an effect holds it.
    EXPECT_EQ(bear->getPhasedOutHeld(), !game->getEffectStatics().isEmpty())
        << "a held creature must keep the effect that releases it";
    if (bear->getPhasedOut()) {
        // Forward again: phased in by hand, whatever still holds it forgets it and ends.
        GameCommand phaseIn;
        auto *attr = phaseIn.MutableExtension(Command_SetCardAttr::ext);
        attr->set_zone(ZoneNames::TABLE);
        attr->set_card_id(bear->getId());
        attr->set_attribute(AttrPhasedOut);
        attr->set_attr_value("0");
        ASSERT_EQ(command(players[1], phaseIn), Response::RespOk);
    }
    EXPECT_FALSE(bear->getPhasedOut());
    EXPECT_FALSE(bear->getPhasedOutHeld());
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(T8691Test, OnBattlefieldIsFalseForAPhasedOutPermanentAndOffTheTable)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    EXPECT_TRUE(serverrules::onBattlefield(bear));
    EXPECT_FALSE(serverrules::onBattlefield(nullptr));
    bear->setPhasedOut(true);
    EXPECT_FALSE(serverrules::onBattlefield(bear));
    bear->setPhasedOut(false);
    Server_Card *inHand = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(inHand, nullptr);
    EXPECT_FALSE(serverrules::onBattlefield(inHand));
}

} // namespace
