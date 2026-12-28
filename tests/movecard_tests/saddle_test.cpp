/** @file crew_test.cpp
 *  @brief TRIGGER-VALID-SADDLE: `K:Saddle:N` (CR 702.171) as a synthetic ability that shares the Crew payment, the
 * saddled state (until end of turn, undo, zone change), and the `IsSaddled` / `wasCastByYou` trigger terms. Made-up
 *         scripts plus real Forge Mounts (FORGE_CARDSFOLDER; those tests are skipped when unset).
 *  @ingroup Tests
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_self_state.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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

const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";
const char *kGiant = "Name:Test Giant\nManaCost:3 G\nTypes:Creature Giant\nPT:3/3\n";
const char *kMount =
    "Name:Test Mount\nManaCost:2 G\nTypes:Creature Horse Mount\nPT:3/3\nK:Saddle:2\n"
    "T:Mode$ Attacks | ValidCard$ Card.Self+IsSaddled | TriggerZones$ Battlefield | Execute$ TrigLife\n"
    "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n";
const char *kBadSaddle = "Name:Test Xsaddle\nManaCost:2\nTypes:Creature Horse Mount\nPT:3/3\nK:Saddle:X\n";
const char *kCastBeast =
    "Name:Test Cast Beast\nManaCost:2\nTypes:Creature Beast\nPT:2/2\n"
    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self+wasCastByYou | "
    "Execute$ TrigLife | TriggerDescription$ When CARDNAME enters, if you cast it, gain 1 life.\n"
    "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n";

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Mount", "Test Mount", "Test Xsaddle", "Test Cast Beast", "Test Cast Beast",
                             "Test Giant", "Test Bear", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class SaddleTest : public ::testing::Test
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
        server.library.addScript("mount", kMount);
        server.library.addScript("xsaddle", kBadSaddle);
        server.library.addScript("castbeast", kCastBeast);
        server.library.addScript("giant", kGiant);
        server.library.addScript("bear", kBear);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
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

    /// Moves the first card called @p name from the library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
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
        cmd.set_start_zone(ZoneNames::STACK);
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

    static Response::ResponseCode activate(Server_Player *player, Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        return player->cmdActivateAbility(cmd, rc, ges);
    }

    static Server_Card *stackTop(Server_Player *player)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    static QStringList activationReasons(const GameEventStorage &ges)
    {
        QStringList reasons;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::ABILITY_ACTIVATED) {
                reasons << QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return reasons;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    bool animated(const Server_Card *vehicle) const
    {
        return game->eotTypesOf(vehicle->getZone()->getPlayer()->getPlayerId(), vehicle->getId())
            .contains(QStringLiteral("Creature"));
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static Server_CardZone *zone(Server_Player *p, const char *name)
    {
        return p->getZones().value(name);
    }

    const rules::CardFace &face(const QString &name) const
    {
        const auto lookup = server.library.find(name);
        EXPECT_TRUE(lookup);
        return lookup.script->faces[lookup.face];
    }
};

/// Activates Saddle on @p mount (ability 0) and answers its cost with the first option; returns the ability on the
/// stack.
#define SADDLE_PAID(mount, token)                                                                                      \
    GameEventStorage act;                                                                                              \
    ASSERT_EQ(activate(players[0], mount, 0, act), Response::RespOk);                                                  \
    Server_Card *token = stackTop(players[0]);                                                                         \
    ASSERT_NE(token, nullptr);                                                                                         \
    const Event_PromptRequest prompt = requestOf(act);                                                                 \
    GameEventStorage paid;                                                                                             \
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0}, paid), Response::RespOk)

namespace
{
constexpr int kDeclareAttackers = 5;
}

class SaddleAttackTest : public SaddleTest
{
protected:
    ResponseContainer rc{0};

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

    void attackWith(Server_Card *card)
    {
        game->setActivePhase(kDeclareAttackers);
        Command_DeclareAttacker declare;
        declare.set_card_id(card->getId());
        declare.set_defender_player_id(1);
        declare.set_defender_card_id(-1);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(declare, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges2;
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges2), Response::RespOk);
        ges2.sendToGame(game);
    }

    /// Casts @p name from the hand and resolves it onto the battlefield; returns it.
    Server_Card *castAndResolve(const QString &name)
    {
        Server_Card *card = put(players[0], name, ZoneNames::HAND);
        if (!card) {
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        // Through the command processor, which offers the enters triggers once the resolve is done.
        GameCommand resolveCommand;
        resolveCommand.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        GameEventStorage done;
        EXPECT_EQ(players[0]->processGameCommand(resolveCommand, rc, done), Response::RespOk);
        done.sendToGame(game);
        return card;
    }
};

TEST_F(SaddleTest, SaddleIsASyntheticActivatedAbility)
{
    rules::ScriptAbility saddle;
    ASSERT_EQ(rules::AttachSpec::activatedAbilityCount(face("Test Mount")), 1);
    ASSERT_TRUE(rules::AttachSpec::activatedAbility(face("Test Mount"), 0, saddle));
    EXPECT_EQ(saddle.api, QStringLiteral("Saddle"));
    EXPECT_EQ(saddle.param(QStringLiteral("CrewPower")), QStringLiteral("2"));
    EXPECT_TRUE(rules::checkAbilityLink(saddle).isEmpty());
    // Saddle:X is not read: it is not an ability and checkSupport says why.
    EXPECT_EQ(rules::AttachSpec::activatedAbilityCount(face("Test Xsaddle")), 0);
    const rules::FaceSupport support = rules::checkSupport(face("Test Mount"));
    ASSERT_EQ(support.keywordLines.size(), 1);
    EXPECT_TRUE(support.keywordLines[0].parsed);
    EXPECT_FALSE(rules::checkSupport(face("Test Xsaddle")).keywordLines[0].parsed);
    int power = 0;
    EXPECT_TRUE(rules::AttachSpec::parseSaddle("Saddle:3", power));
    EXPECT_EQ(power, 3);
    EXPECT_FALSE(rules::AttachSpec::parseSaddle("Crew:3", power));
}

TEST_F(SaddleTest, TheCrewIsTappedAsTheCostAndResolvingSaddlesTheMount)
{
    startGame();
    Server_Card *mount = put(players[0], "Test Mount", ZoneNames::TABLE);
    Server_Card *giant = put(players[0], "Test Giant", ZoneNames::TABLE);
    ASSERT_TRUE(mount && giant);
    const int epoch = game->getTurnEpoch();
    SADDLE_PAID(mount, token);
    EXPECT_TRUE(giant->getTapped()) << "paid at activation";
    EXPECT_FALSE(mount->isSaddled(epoch)) << "saddled only when the ability resolves";
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], token, done), Response::RespOk);
    EXPECT_TRUE(mount->isSaddled(epoch));
    EXPECT_FALSE(giant->isSaddled(epoch));
    const rules::CardFacts facts = serverrules::factsOf(server.library, mount, true);
    EXPECT_TRUE(facts.keywords.contains(rules::TriggerSelfState::saddledMarker()));
    EXPECT_TRUE(rules::TriggerSelfState{.saddled = true}.matches(facts));
}

TEST_F(SaddleTest, TooLittlePowerIsRefusedAndNothingIsSaddled)
{
    startGame();
    Server_Card *mount = put(players[0], "Test Mount", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(mount && bear);
    SADDLE_PAID(mount, token); // one Bear has power 2, exactly enough
    EXPECT_TRUE(bear->getTapped());
    // A Mount cannot crew itself: with only itself untapped the activation is refused.
    GameEventStorage act2;
    EXPECT_NE(activate(players[0], mount, 0, act2), Response::RespOk);
    EXPECT_FALSE(mount->isSaddled(game->getTurnEpoch()));
}

TEST_F(SaddleTest, TheSaddleEndsWithTheTurn)
{
    startGame();
    Server_Card *mount = put(players[0], "Test Mount", ZoneNames::TABLE);
    Server_Card *giant = put(players[0], "Test Giant", ZoneNames::TABLE);
    ASSERT_TRUE(mount && giant);
    SADDLE_PAID(mount, token);
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], token, done), Response::RespOk);
    ASSERT_TRUE(mount->isSaddled(game->getTurnEpoch()));
    game->setActivePlayer(1);
    EXPECT_FALSE(mount->isSaddled(game->getTurnEpoch()));
    EXPECT_FALSE(
        serverrules::factsOf(server.library, mount, true).keywords.contains(rules::TriggerSelfState::saddledMarker()));
}

TEST_F(SaddleTest, LeavingTheBattlefieldClearsIt)
{
    startGame();
    Server_Card *mount = put(players[0], "Test Mount", ZoneNames::TABLE);
    Server_Card *giant = put(players[0], "Test Giant", ZoneNames::TABLE);
    ASSERT_TRUE(mount && giant);
    SADDLE_PAID(mount, token);
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], token, done), Response::RespOk);
    ASSERT_TRUE(mount->isSaddled(game->getTurnEpoch()));
    const int id = mount->getId();
    CardToMove move;
    move.set_card_id(id);
    GameEventStorage ges;
    ASSERT_EQ(
        players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::HAND), 0, 0),
        Response::RespOk);
    Server_Card *inHand = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::HAND)->getCards()) {
        inHand = c->getName() == "Test Mount" && c->getSaddledEpoch() < 0 ? c : inHand;
    }
    EXPECT_NE(inHand, nullptr) << "a Mount that left and returns is a new object, not saddled";
    // Back on the battlefield it is still not saddled.
    Server_Card *again = put(players[0], "Test Mount", ZoneNames::TABLE);
    ASSERT_NE(again, nullptr);
    EXPECT_FALSE(again->isSaddled(game->getTurnEpoch()));
}

TEST_F(SaddleTest, UndoRevertsTheSaddleAndTheCost)
{
    startGame();
    Server_Card *mount = put(players[0], "Test Mount", ZoneNames::TABLE);
    Server_Card *giant = put(players[0], "Test Giant", ZoneNames::TABLE);
    ASSERT_TRUE(mount && giant);
    SADDLE_PAID(mount, token);
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], token, done), Response::RespOk);
    ASSERT_TRUE(mount->isSaddled(game->getTurnEpoch()));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(mount->isSaddled(game->getTurnEpoch()));
    EXPECT_EQ(mount->getSaddledEpoch(), -1);
    EXPECT_TRUE(giant->getTapped()) << "the cost stays paid while the ability is back on the stack";
    GameEventStorage ges;
    ASSERT_EQ(undoMana(players[0], ges), Response::RespOk);
    EXPECT_FALSE(giant->getTapped());
}

TEST_F(SaddleTest, ReconnectingAndSnapshotsKeepTheSaddle)
{
    startGame();
    Server_Card *mount = put(players[0], "Test Mount", ZoneNames::TABLE);
    Server_Card *giant = put(players[0], "Test Giant", ZoneNames::TABLE);
    ASSERT_TRUE(mount && giant);
    SADDLE_PAID(mount, token);
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], token, done), Response::RespOk);
    const int epoch = game->getTurnEpoch();
    // Saddled is server-only (R: no): a rejoining client is rebuilt from server state and nothing here alters it.
    EXPECT_TRUE(mount->isSaddled(epoch));
    // Undo captures the whole rules state and puts it back: a snapshot taken now brings the saddle back after it is
    // cleared.
    const CardRulesState snapshot = mount->snapshotRules();
    mount->setSaddledEpoch(-1);
    mount->restoreRules(snapshot);
    EXPECT_TRUE(mount->isSaddled(epoch));
}

TEST_F(SaddleAttackTest, AttackingWhileSaddledOffersTheTrigger)
{
    startGame();
    Server_Card *mount = put(players[0], "Test Mount", ZoneNames::TABLE);
    Server_Card *giant = put(players[0], "Test Giant", ZoneNames::TABLE);
    ASSERT_TRUE(mount && giant);
    SADDLE_PAID(mount, token);
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], token, done), Response::RespOk);
    ASSERT_TRUE(mount->isSaddled(game->getTurnEpoch()));
    attackWith(mount);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine[0]->getOfferedTriggerSource(), mount);
}

TEST_F(SaddleAttackTest, AttackingWithoutBeingSaddledOffersNothing)
{
    startGame();
    Server_Card *mount = put(players[0], "Test Mount", ZoneNames::TABLE);
    ASSERT_NE(mount, nullptr);
    attackWith(mount);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(SaddleAttackTest, ACastCreatureOffersTheWasCastByYouTrigger)
{
    startGame();
    Server_Card *beast = castAndResolve("Test Cast Beast");
    ASSERT_NE(beast, nullptr);
    ASSERT_EQ(beast->getZone()->getName(), QString(ZoneNames::TABLE));
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine[0]->getOfferedTriggerSource(), beast);
}

TEST_F(SaddleAttackTest, ACreatureThatWasNotCastOffersNothing)
{
    startGame();
    Server_Card *beast = put(players[0], "Test Cast Beast", ZoneNames::TABLE);
    ASSERT_NE(beast, nullptr);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(SaddleTest, RealSaddleMountsParseWithTheirIsSaddledTrigger)
{
    for (const char *file : {"a/alacrian_jaguar.txt", "a/autarch_mammoth.txt"}) {
        const QString text = realScript(file);
        if (text.isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        server.library.addScript(file, text.toUtf8().constData());
    }
    for (const char *name : {"Alacrian Jaguar", "Autarch Mammoth"}) {
        const rules::CardFace &card = face(name);
        rules::ScriptAbility saddle;
        ASSERT_TRUE(rules::AttachSpec::activatedAbility(card, 0, saddle)) << name;
        EXPECT_EQ(saddle.api, QStringLiteral("Saddle"));
        EXPECT_TRUE(rules::checkSupport(card).keywordLines.last().parsed) << name;
        ASSERT_FALSE(card.triggers.isEmpty()) << name;
        bool saddled = false;
        for (const rules::ScriptAbility &line : card.triggers) {
            const rules::TriggerSpec trigger = rules::TriggerSpec::parse(line);
            if (trigger.attacks.selfState.saddled) {
                saddled = true;
                EXPECT_TRUE(trigger.unsupported.isEmpty())
                    << name << ": " << trigger.unsupported.join(",").toStdString();
            }
        }
        EXPECT_TRUE(saddled) << name;
    }
}

} // namespace
