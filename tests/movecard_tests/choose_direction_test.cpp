/** @file choose_direction_test.cpp
 *  @brief CHOOSE-DIRECTION and GAINCONTROL-DIRECTION: the support checks, the left/right pick, each player gaining
 *         the next player's matching permanents (attachments stay attached), and undo. GAINCONTROL-OWNER:
 *         `ChangeController$ CardOwner` gives them back. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_combat_restrictions.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The grouped movecard suite defines the global `RNG_Abstract *rng` (movecard_rng.cpp); this file only uses it.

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

constexpr int kUpkeepPhase = 1;          // phase index of the upkeep step
constexpr int kDeclareAttackersPhase = 5; // phase index of the declare attackers step (add_phase.h)
constexpr int kBarrierScript = 3; // index of the "barrier" entry in kScripts

const char *kScripts[][2] = {
    {"direction", "Name:Test Direction\nManaCost:1 U\nTypes:Sorcery\n"
                  "A:SP$ ChooseDirection | SubAbility$ DBControl\n"
                  "SVar:DBControl:DB$ GainControlVariant | AllValid$ Permanent.nonLand+Other | "
                  "ChangeController$ NextPlayerInChosenDirection\n"},
    {"baredirection", "Name:Test Bare Direction\nManaCost:1 U\nTypes:Sorcery\n"
                      "A:SP$ ChooseDirection\n"},
    {"homecoming", "Name:Test Homecoming\nManaCost:1 U\nTypes:Sorcery\n"
                   "A:SP$ GainControlVariant | AllValid$ Creature | ChangeController$ CardOwner\n"},
    {"barrier", "Name:Test Barrier\nManaCost:4 W\nTypes:Enchantment\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                "Execute$ TrigChooseDirection | TriggerDescription$ choose left or right.\n"
                "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
                "Execute$ TrigChooseDirection | Secondary$ True | TriggerDescription$ choose left or right.\n"
                "SVar:TrigChooseDirection:DB$ ChooseDirection\n"
                "S:Mode$ CantAttack | DefenderNotNearestToYouInChosenDirection$ True | Description$ x\n"
                "SVar:NonStackingEffect:True\n"},
    {"plain", "Name:Test Plain Choice\nManaCost:2\nTypes:Enchantment\n"
              "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
              "Execute$ T1 | TriggerDescription$ choose.\n"
              "SVar:T1:DB$ ChooseDirection\n"},
    {"bear", "Name:Test Bear\nManaCost:1 U\nTypes:Creature Bear\n"
             "PT:2/2\n"},
    {"blade", "Name:Test Blade\nManaCost:1 U\nTypes:Artifact Equipment\n"},
    {"field", "Name:Test Field\nManaCost:1 U\nTypes:Land\n"},
    // Pramikon, Sky Rampart: the same static, kept on its own as it enters, and no NonStackingEffect
    {"pramikon",
     "Name:Test Pramikon\nManaCost:3\nTypes:Legendary Creature Wall\nPT:1/5\n"
     "K:ETBReplacement:Other:ChooseDirection\n"
     "SVar:ChooseDirection:DB$ ChooseDirection | SpellDescription$ As CARDNAME enters, choose left or right.\n"
     "S:Mode$ CantAttack | DefenderNotNearestToYouInChosenDirection$ True | Description$ x\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 8; ++i) {
        for (const char *name : {"Test Direction", "Test Bare Direction", "Test Homecoming", "Test Barrier",
                                 "Test Plain Choice", "Test Bear", "Test Blade", "Test Field", "Test Pramikon"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ChooseDirectionTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    static constexpr int kMaxSeats = 4;
    int seats = 3; ///< how many players startGame() seats (a test may raise it to 4 before starting)
    ServerInfo_User users[kMaxSeats];
    QuietUserInterface *uis[kMaxSeats] = {};
    Server_Game *game = nullptr;
    Server_Player *players[kMaxSeats] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < kMaxSeats; ++i) {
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
                          .maxPlayers = seats,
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
        for (int i = 0; i < seats; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < seats; ++i) {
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

    /// Moves a @p name from the library to the battlefield through the move command, so its enters trigger is offered.
    static Server_Card *enterBattlefield(Server_Player *player, const QString &name)
    {
        Server_Card *inHand = put(player, name, ZoneNames::HAND);
        if (!inHand) {
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(inHand->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return player->getZones().value(ZoneNames::TABLE)->getCard(inHand->getId());
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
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

    /// Whether @p card is on @p player's battlefield.
    static bool controls(Server_Player *player, Server_Card *card)
    {
        return player->getZones().value(ZoneNames::TABLE)->getCards().contains(card);
    }

    /// Resolves the direction spell for player 0 and picks @p option.
    void resolveDirection(int option)
    {
        Server_Card *spell = put(players[0], "Test Direction", ZoneNames::STACK);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
        ASSERT_NE(game->getPendingResolve(), nullptr);
        EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickMode);
        GameEventStorage answer;
        ASSERT_EQ(choose(players[0], pendingId(), option, answer), Response::RespOk) << refusalOf(answer).toStdString();
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    /// Answers the pending PICK_MODE prompt by its option index (0 = left, 1 = right).
    static Response::ResponseCode choose(Server_Player *player, unsigned promptId, int option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.add_option(option);
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    /// Enters a Barrier under @p owner and answers its enters trigger with @p option (0 = left, 1 = right).
    Server_Card *enterBarrierChoosing(int owner, int option)
    {
        Server_Card *barrier = enterBattlefield(players[owner], "Test Barrier");
        EXPECT_NE(barrier, nullptr);
        if (!barrier || !resolveOfferOf(owner, barrier, option)) {
            return nullptr;
        }
        return barrier;
    }

    /// Resolves the trigger offer sourced by @p barrier on @p owner's stack and answers it with @p option.
    bool resolveOfferOf(int owner, Server_Card *barrier, int option)
    {
        Server_Card *offer = nullptr;
        for (Server_Card *card : players[owner]->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && card->getOfferedTriggerSource() == barrier) {
                offer = card;
            }
        }
        EXPECT_NE(offer, nullptr);
        if (!offer) {
            return false;
        }
        GameEventStorage trig;
        EXPECT_EQ(resolve(players[owner], offer, trig), Response::RespOk) << refusalOf(trig).toStdString();
        GameEventStorage answered;
        EXPECT_EQ(choose(players[owner], pendingId(), option, answered), Response::RespOk);
        return true;
    }

    /// The combat restriction reports for player 0's @p attacker going at @p defender.
    int attackReports(Server_Card *attacker, int defender)
    {
        CombatAttack result;
        result.attackerPlayerId = 0;
        result.attackerCardId = attacker->getId();
        result.defenderPlayerId = defender;
        return combatRestrictionIssues(game, server.library, {result}, false).size();
    }
};

TEST_F(ChooseDirectionTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    // CHOOSE-DIRECTION: only a choice the next link reads is automated.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ ChooseDirection | SubAbility$ DBControl")), QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("AB$ ChooseDirection")).contains("choosedirection:unused"));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("AB$ ChooseDirection | Defined$ TriggeredPlayer"))
                    .contains("choosedirection:defined"));
    const QString mass = "DB$ GainControlVariant | AllValid$ Permanent.nonLand+Other | "
                         "ChangeController$ NextPlayerInChosenDirection";
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(mass)), QStringList{});
    // The reason names the API (#1878).
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse(mass + " | Untap$ True")).contains("param:GainControlVariant.Untap"));
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ GainControlVariant | AllValid$ Creature | "
                                                       "ChangeController$ ChooseNextPlayerInChosenDirection"))
                     .isEmpty());
}

TEST_F(ChooseDirectionTest, LeftGivesEachPlayerTheNextPlayersPermanentsAndUndoReturnsThem)
{
    startGame();
    Server_Card *bears[3];
    for (int i = 0; i < 3; ++i) {
        bears[i] = put(players[i], "Test Bear", ZoneNames::TABLE);
    }
    Server_Card *land = put(players[1], "Test Field", ZoneNames::TABLE);
    resolveDirection(0);
    EXPECT_TRUE(controls(players[0], bears[1]));
    EXPECT_TRUE(controls(players[1], bears[2]));
    EXPECT_TRUE(controls(players[2], bears[0]));
    EXPECT_TRUE(controls(players[1], land));
    EXPECT_FALSE(game->isTurnOrderReversed());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        EXPECT_TRUE(controls(players[i], bears[i])) << i;
    }
}

TEST_F(ChooseDirectionTest, RightGoesTheOtherWayAndAttachmentsStayAttached)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *blade = put(players[1], "Test Blade", ZoneNames::TABLE);
    Command_AttachCard attach;
    attach.set_start_zone(ZoneNames::TABLE);
    attach.set_card_id(blade->getId());
    attach.set_target_player_id(players[1]->getPlayerId());
    attach.set_target_zone(ZoneNames::TABLE);
    attach.set_target_card_id(bear->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[1]->cmdAttachCard(attach, rc, ges), Response::RespOk);

    resolveDirection(1);
    EXPECT_TRUE(controls(players[2], bear));
    EXPECT_TRUE(controls(players[2], blade));
    EXPECT_EQ(blade->getParentCard(), bear);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(controls(players[1], bear));
    EXPECT_TRUE(controls(players[1], blade));
    EXPECT_EQ(blade->getParentCard(), bear);
}

TEST_F(ChooseDirectionTest, CardOwnerGivesCreaturesBackAndKeepsAttachmentsAndUndoRetakesThem)
{
    EXPECT_EQ(rules::checkAbilityLink(rules::ScriptAbility::parse(
                  "DB$ GainControlVariant | AllValid$ Creature | ChangeController$ CardOwner")),
              QStringList{});
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *own = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *blade = put(players[1], "Test Blade", ZoneNames::TABLE);
    Command_AttachCard attach;
    attach.set_start_zone(ZoneNames::TABLE);
    attach.set_card_id(blade->getId());
    attach.set_target_player_id(players[1]->getPlayerId());
    attach.set_target_zone(ZoneNames::TABLE);
    attach.set_target_card_id(bear->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[1]->cmdAttachCard(attach, rc, ges), Response::RespOk);
    resolveDirection(0);
    ASSERT_TRUE(controls(players[0], bear));
    ASSERT_TRUE(controls(players[2], own));

    Server_Card *spell = put(players[0], "Test Homecoming", ZoneNames::STACK);
    GameEventStorage home;
    ASSERT_EQ(resolve(players[0], spell, home), Response::RespOk) << refusalOf(home).toStdString();
    EXPECT_TRUE(controls(players[1], bear));
    EXPECT_TRUE(controls(players[0], own));
    EXPECT_TRUE(controls(players[0], blade)); // not a creature: stays where it went
    EXPECT_EQ(blade->getParentCard(), bear);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(controls(players[0], bear));
    EXPECT_TRUE(controls(players[2], own));
    EXPECT_EQ(blade->getParentCard(), bear);
}

namespace
{
QStringList faceReasonsOf(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    if (script.faces.isEmpty()) {
        return {QStringLiteral("unparsed")};
    }
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    reasons.removeDuplicates();
    return reasons;
}
} // namespace

TEST_F(ChooseDirectionTest, ABarrierFaceIsReadableAndAStaticWithNoChooserIsNot)
{
    EXPECT_EQ(faceReasonsOf(QString::fromUtf8(kScripts[kBarrierScript][1])), QStringList{});
    const QString noChooser = "Name:Test X\nTypes:Enchantment\n"
                              "S:Mode$ CantAttack | DefenderNotNearestToYouInChosenDirection$ True\n";
    EXPECT_TRUE(faceReasonsOf(noChooser).contains("static:CantAttack.chosenDirection"));
    // A choice with a follow-up that is not a read of it stays manual.
    EXPECT_TRUE(faceReasonsOf("Name:Test Y\nTypes:Enchantment\n"
                              "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ T1\n"
                              "SVar:T1:DB$ ChooseDirection | SubAbility$ T2\nSVar:T2:DB$ GainLife | LifeAmount$ 1\n"
                              "S:Mode$ CantAttack | DefenderNotNearestToYouInChosenDirection$ True\n")
                    .contains("choosedirection:unused"));
    // A closing trigger choice with no CantAttack static on the face to read it stays manual.
    EXPECT_TRUE(faceReasonsOf("Name:Test Z\nTypes:Enchantment\n"
                              "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ T1\n"
                              "SVar:T1:DB$ ChooseDirection\n")
                    .contains("choosedirection:unused"));
    // A trigger the server runs only off the battlefield (dies, leaves) cannot keep the choice: still refused.
    for (const char *mode : {"Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self",
                             "Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self",
                             "Mode$ Sacrificed | ValidCard$ Card.Self"}) {
        EXPECT_TRUE(
            faceReasonsOf(QStringLiteral("Name:Test D\nTypes:Enchantment\nT:%1 | Execute$ T1\n"
                                         "SVar:T1:DB$ ChooseDirection\n"
                                         "S:Mode$ CantAttack | DefenderNotNearestToYouInChosenDirection$ True\n")
                              .arg(QLatin1String(mode)))
                .contains("choosedirection:unused"))
            << mode;
    }
    // So does a bare choice reached from a top-level ability, which the server cannot run off the battlefield.
    EXPECT_TRUE(faceReasonsOf("Name:Test W\nTypes:Sorcery\n"
                              "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ D1\n"
                              "SVar:D1:DB$ ChooseDirection\n"
                              "S:Mode$ CantAttack | DefenderNotNearestToYouInChosenDirection$ True\n")
                    .contains("choosedirection:unused"));
}

TEST_F(ChooseDirectionTest, BarrierKeepsTheDirectionAndNewChoiceReplacesItAndLeavingEndsIt)
{
    seats =
        4; // "the nearest opponent in that direction" needs two opponents on each side to be told from "an opponent"
    startGame();
    // Enters under player 0, and its enters trigger is offered.
    Server_Card *inHand = put(players[0], "Test Barrier", ZoneNames::HAND);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(0);
    cmd->set_start_zone(ZoneNames::HAND);
    cmd->set_target_player_id(0);
    cmd->set_target_zone(ZoneNames::TABLE);
    cmd->set_x(0);
    cmd->set_y(0);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(inHand->getId());
    ResponseContainer moveRc(0);
    GameEventStorage moveGes;
    ASSERT_EQ(players[0]->processGameCommand(command, moveRc, moveGes), Response::RespOk);
    Server_Card *barrier = players[0]->getZones().value(ZoneNames::TABLE)->getCard(inHand->getId());
    ASSERT_NE(barrier, nullptr);
    Server_Card *offer = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offer = card;
        }
    }
    ASSERT_NE(offer, nullptr);
    GameEventStorage trig;
    ASSERT_EQ(resolve(players[0], offer, trig), Response::RespOk) << refusalOf(trig).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answered;
    ASSERT_EQ(choose(players[0], pendingId(), 0, answered), Response::RespOk) << refusalOf(answered).toStdString();
    EXPECT_EQ(barrier->getChosenParity(), QStringLiteral("Left"));

    Server_Card *a = put(players[0], "Test Bear", ZoneNames::TABLE);
    auto attack = [&](int defender) {
        CombatAttack result;
        result.attackerPlayerId = 0;
        result.attackerCardId = a->getId();
        result.defenderPlayerId = defender;
        return combatRestrictionIssues(game, server.library, {result}, false);
    };
    EXPECT_TRUE(attack(3).isEmpty()); // left of player 0 is the previous seat
    EXPECT_EQ(attack(1).size(), 1);
    EXPECT_EQ(attack(2).size(), 1); // an opponent that is not the nearest one on that side is refused too

    // Undoing the choice puts the old (empty) direction back.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(barrier->getChosenParity().isEmpty());
    EXPECT_TRUE(attack(1).isEmpty());
    EXPECT_TRUE(attack(2).isEmpty());
    // Choose again; the upkeep trigger replaces the choice.
    GameEventStorage again;
    ASSERT_EQ(resolve(players[0], offer, again), Response::RespOk) << refusalOf(again).toStdString();
    GameEventStorage left;
    ASSERT_EQ(choose(players[0], pendingId(), 0, left), Response::RespOk);
    ASSERT_EQ(barrier->getChosenParity(), QStringLiteral("Left"));
    game->setActivePhase(kUpkeepPhase);
    Server_Card *upkeep = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            upkeep = card;
        }
    }
    ASSERT_NE(upkeep, nullptr);
    GameEventStorage second;
    ASSERT_EQ(resolve(players[0], upkeep, second), Response::RespOk) << refusalOf(second).toStdString();
    GameEventStorage right;
    ASSERT_EQ(choose(players[0], pendingId(), 1, right), Response::RespOk);
    EXPECT_EQ(barrier->getChosenParity(), QStringLiteral("Right"));
    EXPECT_TRUE(attack(1).isEmpty());
    EXPECT_EQ(attack(2).size(), 1);
    EXPECT_EQ(attack(3).size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(barrier->getChosenParity(), QStringLiteral("Left"));

    // With the Barrier gone the restriction ends.
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    Server_CardZone *grave = players[0]->getZones().value(ZoneNames::GRAVE);
    CardToMove move;
    move.set_card_id(barrier->getId());
    GameEventStorage gone;
    ASSERT_EQ(players[0]->moveCard(gone, table, {&move}, grave, 0, 0), Response::RespOk);
    EXPECT_TRUE(attack(1).isEmpty());
    EXPECT_TRUE(attack(2).isEmpty());
    EXPECT_TRUE(attack(3).isEmpty());
}

TEST_F(ChooseDirectionTest, TheRealMysticBarrierScriptIsReadable)
{
    const QString path = qEnvironmentVariable("FORGE_CARDSFOLDER") + QStringLiteral("/m/mystic_barrier.txt");
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        GTEST_SKIP() << "no Forge card folder at " << path.toStdString();
    }
    EXPECT_EQ(faceReasonsOf(QString::fromUtf8(file.readAll())), QStringList{});
}

TEST_F(ChooseDirectionTest, ABareChoiceWithNoStaticOnATriggerIsNeverOfferedOrKept)
{
    startGame();
    Server_Card *plain = enterBattlefield(players[0], "Test Plain Choice");
    ASSERT_NE(plain, nullptr);
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        EXPECT_FALSE(card->isOfferedTrigger()) << "a choice nothing reads must not be offered";
    }
    EXPECT_TRUE(plain->getChosenParity().isEmpty());
}

TEST_F(ChooseDirectionTest, ABarrierDeclarationAgainstTheWrongOpponentIsReportedByTheRealFlow)
{
    seats = 4;
    startGame();
    Server_Card *barrier = enterBattlefield(players[0], "Test Barrier");
    ASSERT_NE(barrier, nullptr);
    Server_Card *offer = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offer = card;
        }
    }
    ASSERT_NE(offer, nullptr);
    GameEventStorage trig;
    ASSERT_EQ(resolve(players[0], offer, trig), Response::RespOk) << refusalOf(trig).toStdString();
    GameEventStorage answered;
    ASSERT_EQ(choose(players[0], pendingId(), 0, answered), Response::RespOk);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    bear->setPT("2/2");
    game->setActivePhase(kDeclareAttackersPhase);
    Server_Card *second = put(players[0], "Test Bear", ZoneNames::TABLE);
    second->setPT("2/2");
    auto declare = [&](Server_Card *attacker, int defender) {
        ResponseContainer rc(0);
        Command_DeclareAttacker attack;
        attack.set_card_id(attacker->getId());
        attack.set_defender_player_id(players[defender]->getPlayerId());
        attack.set_defender_card_id(-1);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDeclareAttacker(attack, rc, ges), Response::RespOk);
        // Summoning sickness is also reported (the bear just arrived); only the Barrier's own report is counted.
        int barrierIssues = 0;
        for (const CombatIssue &issue : game->getCombat().getIssues()) {
            barrierIssues += issue.reason.contains(QStringLiteral("Test Barrier")) ? 1 : 0;
        }
        return barrierIssues;
    };
    EXPECT_EQ(declare(bear, 1), 1); // not the nearest on the left
    // A fresh attacker for the second check: the first bear is already declared. Counted issues are all attackers'.
    const int firstOnly = declare(second, 3);
    EXPECT_EQ(firstOnly, 1); // only the first bear's report remains
    Server_Card *third = put(players[0], "Test Bear", ZoneNames::TABLE);
    third->setPT("2/2");
    EXPECT_EQ(declare(third, 2), 2); // a wrong opponent adds its own report: the delta is one
}

TEST_F(ChooseDirectionTest, TwoBarriersKeepOnlyTheLastChosenDirection)
{
    seats = 4;
    startGame();
    auto enterAndChoose = [&](int owner, int key) -> Server_Card * {
        Server_Card *barrier = enterBattlefield(players[owner], "Test Barrier");
        EXPECT_NE(barrier, nullptr);
        Server_Card *offer = nullptr;
        for (Server_Card *card : players[owner]->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                offer = card;
            }
        }
        EXPECT_NE(offer, nullptr);
        if (!barrier || !offer) {
            return nullptr;
        }
        GameEventStorage trig;
        EXPECT_EQ(resolve(players[owner], offer, trig), Response::RespOk) << refusalOf(trig).toStdString();
        GameEventStorage answered;
        EXPECT_EQ(choose(players[owner], pendingId(), key, answered), Response::RespOk);
        return barrier;
    };
    Server_Card *first = enterAndChoose(0, 0); // left
    ASSERT_NE(first, nullptr);
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::TABLE);
    auto attack = [&](int defender) {
        CombatAttack result;
        result.attackerPlayerId = 0;
        result.attackerCardId = a->getId();
        result.defenderPlayerId = defender;
        return combatRestrictionIssues(game, server.library, {result}, false);
    };
    EXPECT_TRUE(attack(3).isEmpty());
    EXPECT_EQ(attack(1).size(), 1);
    Server_Card *second = enterAndChoose(1, 1); // right: the last chosen direction
    ASSERT_NE(second, nullptr);
    EXPECT_TRUE(attack(1).isEmpty()) << "the earlier Barrier's left must not stack with the later right";
    EXPECT_EQ(attack(3).size(), 1);
    EXPECT_EQ(attack(2).size(), 1);
    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    EXPECT_EQ(first->getChosenParity(), QStringLiteral("Left"));
    EXPECT_TRUE(second->getChosenParity().isEmpty());
    EXPECT_TRUE(attack(3).isEmpty());
    EXPECT_EQ(attack(1).size(), 1);
}

TEST_F(ChooseDirectionTest, TheOlderBarrierAppliesAgainWhenTheNewerOneLeavesAndUndoNeedsNothingSpecial)
{
    seats = 4;
    startGame();
    auto enterAndChoose = [&](int owner, int key) -> Server_Card * {
        Server_Card *barrier = enterBattlefield(players[owner], "Test Barrier");
        EXPECT_NE(barrier, nullptr);
        Server_Card *offer = nullptr;
        for (Server_Card *card : players[owner]->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                offer = card;
            }
        }
        EXPECT_NE(offer, nullptr);
        if (!barrier || !offer) {
            return nullptr;
        }
        GameEventStorage trig;
        EXPECT_EQ(resolve(players[owner], offer, trig), Response::RespOk) << refusalOf(trig).toStdString();
        GameEventStorage answered;
        EXPECT_EQ(choose(players[owner], pendingId(), key, answered), Response::RespOk);
        return barrier;
    };
    Server_Card *older = enterAndChoose(0, 0); // left
    ASSERT_NE(older, nullptr);
    Server_Card *newer = enterAndChoose(1, 1); // right: the newer Barrier's direction wins while both are here
    ASSERT_NE(newer, nullptr);
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::TABLE);
    auto attack = [&](int defender) {
        CombatAttack result;
        result.attackerPlayerId = 0;
        result.attackerCardId = a->getId();
        result.defenderPlayerId = defender;
        return combatRestrictionIssues(game, server.library, {result}, false);
    };
    EXPECT_TRUE(attack(1).isEmpty());
    EXPECT_EQ(attack(3).size(), 1);
    // The older Barrier's own choice was never rewritten.
    EXPECT_EQ(older->getChosenParity(), QStringLiteral("Left"));

    // The newer Barrier leaves: the older one's left applies again (CR 611.3a).
    Server_CardZone *table = players[1]->getZones().value(ZoneNames::TABLE);
    Server_CardZone *grave = players[1]->getZones().value(ZoneNames::GRAVE);
    CardToMove move;
    move.set_card_id(newer->getId());
    GameEventStorage gone;
    ASSERT_EQ(players[1]->moveCard(gone, table, {&move}, grave, 0, 0), Response::RespOk);
    EXPECT_TRUE(attack(3).isEmpty());
    EXPECT_EQ(attack(1).size(), 1);
    EXPECT_EQ(attack(2).size(), 1);
}

TEST_F(ChooseDirectionTest, UndoingTheNewerBarriersChoiceBringsTheOlderOnesDirectionBack)
{
    seats = 4;
    startGame();
    auto enterAndChoose = [&](int owner, int key) -> Server_Card * {
        Server_Card *barrier = enterBattlefield(players[owner], "Test Barrier");
        EXPECT_NE(barrier, nullptr);
        Server_Card *offer = nullptr;
        for (Server_Card *card : players[owner]->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                offer = card;
            }
        }
        EXPECT_NE(offer, nullptr);
        if (!barrier || !offer) {
            return nullptr;
        }
        GameEventStorage trig;
        EXPECT_EQ(resolve(players[owner], offer, trig), Response::RespOk) << refusalOf(trig).toStdString();
        GameEventStorage answered;
        EXPECT_EQ(choose(players[owner], pendingId(), key, answered), Response::RespOk);
        return barrier;
    };
    Server_Card *older = enterAndChoose(0, 0); // left
    Server_Card *newer = enterAndChoose(1, 1); // right
    ASSERT_NE(older, nullptr);
    ASSERT_NE(newer, nullptr);
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::TABLE);
    auto attack = [&](int defender) {
        CombatAttack result;
        result.attackerPlayerId = 0;
        result.attackerCardId = a->getId();
        result.defenderPlayerId = defender;
        return combatRestrictionIssues(game, server.library, {result}, false);
    };
    EXPECT_TRUE(attack(1).isEmpty());
    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    EXPECT_TRUE(newer->getChosenParity().isEmpty());
    EXPECT_EQ(older->getChosenParity(), QStringLiteral("Left"));
    EXPECT_TRUE(attack(3).isEmpty());
    EXPECT_EQ(attack(1).size(), 1);
}

TEST_F(ChooseDirectionTest, ABarrierChoosingLeavesAPramikonsOwnDirectionAlone)
{
    seats = 4;
    startGame();
    // Pramikon (no NonStackingEffect) enters under player 3 and chooses left as it enters.
    Server_Card *pramikon = put(players[3], "Test Pramikon", ZoneNames::STACK);
    ASSERT_NE(pramikon, nullptr);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[3], pramikon, cast), Response::RespOk) << refusalOf(cast).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage left;
    ASSERT_EQ(choose(players[3], pendingId(), 0, left), Response::RespOk);
    ASSERT_EQ(pramikon->getChosenParity(), QStringLiteral("Left"));
    // A Barrier enters under player 0 and chooses right: it replaces other Barriers' choices, not Pramikon's.
    Server_Card *barrier = enterBattlefield(players[0], "Test Barrier");
    ASSERT_NE(barrier, nullptr);
    Server_Card *offer = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offer = card;
        }
    }
    ASSERT_NE(offer, nullptr);
    GameEventStorage trig;
    ASSERT_EQ(resolve(players[0], offer, trig), Response::RespOk) << refusalOf(trig).toStdString();
    GameEventStorage right;
    ASSERT_EQ(choose(players[0], pendingId(), 1, right), Response::RespOk);
    EXPECT_EQ(barrier->getChosenParity(), QStringLiteral("Right"));
    EXPECT_EQ(pramikon->getChosenParity(), QStringLiteral("Left")) << "the Barrier must not clear Pramikon's choice";
    // Both statics bar: the seats on either side of player 0 are each barred by one of them.
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(a, nullptr);
    auto attack = [&](int defender) {
        CombatAttack result;
        result.attackerPlayerId = 0;
        result.attackerCardId = a->getId();
        result.defenderPlayerId = defender;
        return combatRestrictionIssues(game, server.library, {result}, false);
    };
    EXPECT_FALSE(attack(1).isEmpty());
    EXPECT_FALSE(attack(3).isEmpty());
    // Undoing the Barrier's choice puts nothing back on Pramikon and leaves its restriction in force.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(barrier->getChosenParity().isEmpty());
    EXPECT_EQ(pramikon->getChosenParity(), QStringLiteral("Left"));
    EXPECT_EQ(attack(1).size() + attack(3).size(), 1) << "Pramikon alone bars exactly one of the two neighbours";
}

TEST_F(ChooseDirectionTest, AReChoiceIsTheMostRecentChoiceEvenWhenAnotherBarrierEnteredLater)
{
    seats = 4;
    startGame();
    Server_Card *a = enterBarrierChoosing(0, 0); // A enters choosing left
    Server_Card *b = enterBarrierChoosing(1, 1); // B enters choosing right
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    EXPECT_EQ(attackReports(bear, 1), 0); // right is the latest choice
    EXPECT_EQ(attackReports(bear, 3), 1);
    // A's upkeep trigger chooses left again: that is now the most recent choice, whatever the entry order.
    game->setActivePhase(kUpkeepPhase);
    ASSERT_TRUE(resolveOfferOf(0, a, 0));
    EXPECT_EQ(attackReports(bear, 3), 0);
    EXPECT_EQ(attackReports(bear, 1), 1);
    EXPECT_EQ(attackReports(bear, 2), 1);
}

TEST_F(ChooseDirectionTest, WithTheNewestChoiceGoneTheNextMostRecentChoiceApplies)
{
    seats = 4;
    startGame();
    Server_Card *a = enterBarrierChoosing(0, 0); // left
    Server_Card *b = enterBarrierChoosing(1, 1); // right
    Server_Card *c = enterBarrierChoosing(2, 0); // left: the newest permanent
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    ASSERT_NE(c, nullptr);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    // A chooses right at its controller's upkeep, then B chooses left at its controller's: B holds the latest choice.
    game->setActivePhase(kUpkeepPhase);
    ASSERT_TRUE(resolveOfferOf(0, a, 1));
    game->setActivePlayer(1);
    game->setActivePhase(0);
    game->setActivePhase(kUpkeepPhase);
    ASSERT_TRUE(resolveOfferOf(1, b, 0));
    EXPECT_EQ(attackReports(bear, 3), 0);
    EXPECT_EQ(attackReports(bear, 1), 1);
    // B leaves: A's right is the most recent choice still on the battlefield (C is newer but chose earlier).
    Server_CardZone *table = players[1]->getZones().value(ZoneNames::TABLE);
    Server_CardZone *grave = players[1]->getZones().value(ZoneNames::GRAVE);
    CardToMove move;
    move.set_card_id(b->getId());
    GameEventStorage gone;
    ASSERT_EQ(players[1]->moveCard(gone, table, {&move}, grave, 0, 0), Response::RespOk);
    EXPECT_EQ(attackReports(bear, 1), 0);
    EXPECT_EQ(attackReports(bear, 3), 1);
}

TEST_F(ChooseDirectionTest, UndoingAReChoiceRestoresTheEarlierChoiceAndItsPlaceInTheOrder)
{
    seats = 4;
    startGame();
    Server_Card *a = enterBarrierChoosing(0, 0); // left
    Server_Card *b = enterBarrierChoosing(1, 1); // right: the latest choice
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    game->setActivePhase(kUpkeepPhase);
    ASSERT_TRUE(resolveOfferOf(0, a, 0)); // A chooses left again
    EXPECT_EQ(attackReports(bear, 3), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    // A is back to its first choice, which is older than B's: B's right is the effective direction again.
    EXPECT_EQ(a->getChosenParity(), QStringLiteral("Left"));
    EXPECT_EQ(attackReports(bear, 1), 0);
    EXPECT_EQ(attackReports(bear, 3), 1);
    // The order was restored too: the next choice of A's is again the most recent one.
    ASSERT_TRUE(resolveOfferOf(0, a, 0));
    EXPECT_EQ(attackReports(bear, 3), 0);
}

TEST_F(ChooseDirectionTest, ADirectionNothingReadsStaysManual)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Bare Direction", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

} // namespace
