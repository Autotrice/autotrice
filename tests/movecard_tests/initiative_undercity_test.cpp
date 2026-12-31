/** @file initiative_undercity_test.cpp
 *  @brief End-to-end tests for The Initiative and The Undercity (CR 725, CR 701.49d, and Dig WithCounters).
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QCoreApplication>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_player_properties_changed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_player.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// Grouped in movecard_suite (movecard_rng.cpp defines RNG_Abstract *rng).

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
    {"test_initiative", "Name:Test Initiative\nManaCost:2 W\nTypes:Sorcery\nA:SP$ TakeInitiative | SpellDescription$ "
                        "You take the initiative.\n"},
    {"test_targeted_initiative",
     "Name:Test Targeted Initiative\nManaCost:2 U\nTypes:Sorcery\nA:SP$ TakeInitiative | ValidTgts$ Player | "
     "Defined$ Targeted | SpellDescription$ Target player takes the initiative.\n"},
    {"test_crown", "Name:Test Crown\nManaCost:2 W\nTypes:Sorcery\nA:SP$ BecomeMonarch | Defined$ You | "
                   "SpellDescription$ You become the monarch.\n"},
    {"test_dungeon_lord",
     "Name:Test Dungeon Lord\nManaCost:2 W\nTypes:Creature Human Knight\nPT:2/2\n"
     "S:Mode$ Continuous | Affected$ Creature.YouCtrl+Other | AddPower$ 1 | AddToughness$ 1 | "
     "CheckSVar$ CompletedCheck | SVarCompare$ GE1 | Description$ Other creatures you control get +1/+1 as long as "
     "you've completed a dungeon.\n"
     "SVar:CompletedCheck:DungeonsCompleted$Amount\n"},
    {"test_dungeon_branch", "Name:Test Dungeon Branch\nManaCost:1 W\nTypes:Sorcery\n"
                            "A:SP$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE1 | "
                            "TrueSubAbility$ DBGainTwo | FalseSubAbility$ DBGainOne\n"
                            "SVar:DBGainTwo:DB$ GainLife | LifeAmount$ 2\n"
                            "SVar:DBGainOne:DB$ GainLife | LifeAmount$ 1\n"
                            "SVar:X:DungeonsCompleted$Amount\n"},
    {"venture",
     "Name:Test Venture\nManaCost:1 W\nTypes:Sorcery\nA:SP$ Venture | SpellDescription$ Venture into the dungeon.\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nManaCost:no cost\nTypes:Basic Land Forest\n"},
};

const char *kTokens[][2] = {
    {"undercity",
     "Name:Undercity\nManaCost:no cost\nTypes:Dungeon Undercity\n"
     "K:You can't enter this dungeon unless you \"venture into Undercity.\"\n"
     "K:Dungeon:Entrance,Forge,Well,Trap,Arena,Stash,Archives,Catacombs,Throne\n"
     "SVar:Entrance:DB$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Land.Basic | ChangeTypeDesc$ "
     "basic land | RoomName$ Secret Entrance | NextRoom$ Forge,Well | SpellDescription$ Search your library for a "
     "basic land card, reveal it, put it into your hand, then shuffle.\n"
     "SVar:Forge:DB$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 2 | RoomName$ Forge | "
     "NextRoom$ Trap,Arena | SpellDescription$ Put two +1/+1 counters on target creature.\n"
     "SVar:Well:DB$ Scry | ScryNum$ 2 | RoomName$ Lost Well | NextRoom$ Arena,Stash | SpellDescription$ Scry 2.\n"
     "SVar:Trap:DB$ LoseLife | ValidTgts$ Player | LifeAmount$ 5 | RoomName$ Trap! | NextRoom$ Archives | "
     "SpellDescription$ Target player loses 5 life.\n"
     "SVar:Arena:DB$ Goad | ValidTgts$ Creature | RoomName$ Arena | NextRoom$ Archives,Catacombs | SpellDescription$ "
     "Goad target creature.\n"
     "SVar:Stash:DB$ Token | TokenScript$ c_a_treasure_sac | RoomName$ Stash | NextRoom$ Catacombs | SpellDescription$ "
     "Create a Treasure token.\n"
     "SVar:Archives:DB$ Draw | RoomName$ Archive | NextRoom$ Throne | SpellDescription$ Draw a card.\n"
     "SVar:Catacombs:DB$ Token | TokenScript$ b_4_1_skeleton_menace | RoomName$ Catacombs | NextRoom$ Throne | "
     "SpellDescription$ Create a 4/1 black Skeleton creature token with menace.\n"
     "SVar:Throne:DB$ Dig | DigNum$ 10 | Reveal$ True | ChangeValid$ Creature | DestinationZone$ Battlefield | "
     "WithCounters$ P1P1 | WithCountersAmount$ 3 | RememberChanged$ True | LibraryPosition2$ 0 | SkipReorder$ True | "
     "SubAbility$ DBPump | RoomName$ Throne of the Dead Three | SpellDescription$ Reveal the top ten cards of your "
     "library. Put a creature card from among them onto the battlefield with three +1/+1 counters on it. It gains "
     "hexproof until your next turn. Then shuffle.\n"
     "SVar:DBPump:DB$ Pump | Defined$ Remembered | KW$ Hexproof | Duration$ UntilYourNextTurn | SubAbility$ DBShuffle\n"
     "SVar:DBShuffle:DB$ Shuffle | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"test_crypt",
     "Name:Test Crypt\nTypes:Dungeon\nK:Dungeon:Gate,Left,Right,Vault\n"
     "SVar:Gate:DB$ GainLife | LifeAmount$ 1 | RoomName$ Gate | NextRoom$ Left,Right | SpellDescription$ Gain 1 life.\n"
     "SVar:Left:DB$ GainLife | LifeAmount$ 2 | RoomName$ Left Hall | NextRoom$ Vault | SpellDescription$ Gain 2 life.\n"
     "SVar:Right:DB$ GainLife | LifeAmount$ 3 | RoomName$ Right Hall | NextRoom$ Vault | SpellDescription$ Gain 3 "
     "life.\n"
     "SVar:Vault:DB$ GainLife | LifeAmount$ 4 | RoomName$ Vault | SpellDescription$ Gain 4 life.\n"},
    {"c_a_treasure_sac", "Name:Treasure Token\nManaCost:no cost\nTypes:Artifact Treasure\n"
                         "A:AB$ Mana | Cost$ T Sac<1/CARDNAME> | Produced$ Any | SpellDescription$ {T}, Sacrifice this "
                         "artifact: Add one mana of any color.\n"},
    {"b_4_1_skeleton_menace",
     "Name:Skeleton Token\nManaCost:no cost\nColors:black\nTypes:Creature Skeleton\nPT:4/1\nK:Menace\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Initiative", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Venture", "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Forest", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Targeted Initiative", "main");
        deck.addCard("Test Dungeon Lord", "main");
        deck.addCard("Test Dungeon Branch", "main");
        deck.addCard("Test Crown", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class InitiativeUndercityTest : public ::testing::Test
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
        for (const auto &token : kTokens) {
            server.library.addTokenScript(token[0], token[1]);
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

    void startGame(bool commanderRules = true)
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
                          .commanderRules = commanderRules,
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
        for (int i = 0; i < 3; ++i) {
            Command_CreateCounter cmd;
            cmd.set_counter_name("life");
            cmd.set_value(40);
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdCreateCounter(cmd, rc, ges), Response::RespOk);
        }
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> before = to->getCards();
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *c : to->getCards()) {
                    if (!before.contains(c)) {
                        return c;
                    }
                }
                return nullptr;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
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

    static void pick(Server_Player *player, const GameEventStorage &asked, unsigned option, GameEventStorage &next)
    {
        const Event_PromptRequest ask = requestOf(asked);
        ASSERT_TRUE(ask.has_prompt());
        ASSERT_EQ(answer(player, ask.prompt().prompt_id(), {option}, next), Response::RespOk);
    }

    static Response::ResponseCode arrow(Server_Player *player, Server_Card *from, Server_Card *to)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(to->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(to->getZone()->getName().toStdString());
        cmd.set_target_card_id(to->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode arrowPlayer(Server_Player *player, Server_Card *from, Server_Player *toPlayer)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(toPlayer->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Server_Card *dungeonOf(Server_Player *player)
    {
        const QList<Server_Card *> cards = player->getZones().value(ZoneNames::COMMAND)->getCards();
        for (Server_Card *card : cards) {
            if (!card->getTokenScript().isEmpty()) {
                return card;
            }
        }
        return nullptr;
    }

    static int roomOf(Server_Card *dungeon)
    {
        const int id = dungeon->counterIdForType(QStringLiteral("room"));
        return id >= 0 ? dungeon->getCounter(id) : 0;
    }

    static Server_Card *topOfStack(Server_Player *player)
    {
        const QList<Server_Card *> cards = player->getZones().value(ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *c : player->getZones().value(zone)->getCards()) {
            if (c->getName() == name) {
                ++n;
            }
        }
        return n;
    }

    static int lifeOf(Server_Player *player)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == QLatin1String("life")) {
                return c->getCount();
            }
        }
        return -1;
    }

    static Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdDeclareAttacker(cmd, rc, ges);
    }

    static Response::ResponseCode confirmCombat(Server_Player *player)
    {
        Command_ConfirmCombat cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdConfirmCombat(cmd, rc, ges);
    }

    static Response::ResponseCode confirmBlocks(Server_Player *player)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::BLOCKERS);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdConfirmCombat(cmd, rc, ges);
    }

    static Response::ResponseCode setPhase(Server_Player *player, int phase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase);
        ResponseContainer rc(0);
        GameEventStorage ges;
        passAsJudge(command, ges);
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode nextTurn(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        ResponseContainer rc(0);
        GameEventStorage ges;
        passAsJudge(command, ges);
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode dealCombat(Server_Player *player, const QList<CombatAssignment> &assignments)
    {
        Command_DealCombatDamage cmd;
        for (const CombatAssignment &a : assignments) {
            cmd.add_assignments()->CopyFrom(a);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdDealCombatDamage(cmd, rc, ges);
    }
};

TEST_F(InitiativeUndercityTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Venture | Undercity$ True")), QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Venture | Undercity$ False")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ RingTemptsYou | Undercity$ True")).isEmpty());

    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "DB$ Dig | DigNum$ 10 | DestinationZone$ Battlefield | WithCounters$ P1P1 | WithCountersAmount$ 3")),
              QStringList{});
    EXPECT_FALSE(checkAbilityLink(
                     ScriptAbility::parse(
                         "DB$ Dig | DigNum$ 10 | DestinationZone$ Hand | WithCounters$ P1P1 | WithCountersAmount$ 3"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(
                                      "DB$ Dig | DigNum$ 10 | DestinationZone$ Battlefield | WithCounters$ Decayed"))
                     .isEmpty());

    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("TakeInitiative")), nullptr);
}

TEST_F(InitiativeUndercityTest, TakeInitiativeEntersUndercityResolvesSecretEntranceAndUndoes)
{
    startGame();
    Server_Player *a = players[0];

    GameEventStorage ges;
    ASSERT_EQ(resolve(a, put(a, "Test Initiative", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::INITIATIVE), 0);

    Server_Card *dungeon = dungeonOf(a);
    ASSERT_NE(dungeon, nullptr);
    EXPECT_EQ(dungeon->getName(), QStringLiteral("Undercity"));
    EXPECT_EQ(dungeon->getTokenScript(), QStringLiteral("undercity"));
    EXPECT_EQ(roomOf(dungeon), 1);
    EXPECT_EQ(dungeon->getAnnotation(), QStringLiteral("Room: Secret Entrance"));

    Server_Card *roomOffer = topOfStack(a);
    ASSERT_NE(roomOffer, nullptr);
    EXPECT_TRUE(roomOffer->isOfferedTrigger());
    EXPECT_EQ(roomOffer->getOfferedTriggerSvar(), QStringLiteral("Entrance"));

    // Undo before resolving the room reverts both the initiative designation and Undercity.
    ASSERT_EQ(undoResolve(a), Response::RespOk);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::INITIATIVE), -1);
    EXPECT_EQ(dungeonOf(a), nullptr);
    EXPECT_EQ(topOfStack(a)->getName(), QStringLiteral("Test Initiative"));

    // Re-resolve and resolve Secret Entrance -> searches a basic land into hand.
    GameEventStorage ges2;
    ASSERT_EQ(resolve(a, topOfStack(a), ges2), Response::RespOk);
    Server_Card *entranceOffer = topOfStack(a);
    ASSERT_NE(entranceOffer, nullptr);
    GameEventStorage searchAsked;
    ASSERT_EQ(resolve(a, entranceOffer, searchAsked), Response::RespOk);
    GameEventStorage searched;
    pick(a, searchAsked, 0, searched);
    EXPECT_EQ(count(a, ZoneNames::HAND, "Forest"), 1);
}

TEST_F(InitiativeUndercityTest, FullUndercityPathForgeArenaCatacombsThroneAndCompletion)
{
    startGame();
    Server_Player *a = players[0];
    Server_Card *bear = put(a, "Test Bear", ZoneNames::TABLE);
    Server_Card *oppBear = put(players[1], "Test Bear", ZoneNames::TABLE);

    // 1. Secret Entrance (enter Undercity via TakeInitiative)
    GameEventStorage g1;
    ASSERT_EQ(resolve(a, put(a, "Test Initiative", ZoneNames::STACK), g1), Response::RespOk);
    // Resolve room 1 quickly (or pick Forest)
    GameEventStorage sAsk;
    ASSERT_EQ(resolve(a, topOfStack(a), sAsk), Response::RespOk);
    GameEventStorage sDone;
    pick(a, sAsk, 0, sDone);

    // 2. Taking initiative again while holding it advances Undercity -> choose Forge (0) vs Lost Well (1)
    GameEventStorage g2;
    ASSERT_EQ(resolve(a, put(a, "Test Initiative", ZoneNames::STACK), g2), Response::RespOk);
    const Event_PromptRequest roomAsk = requestOf(g2);
    ASSERT_TRUE(roomAsk.has_prompt());
    ASSERT_EQ(roomAsk.prompt().options_size(), 2);
    EXPECT_EQ(QString::fromStdString(roomAsk.prompt().options(0).group()), QStringLiteral("dungeon:undercity"));
    EXPECT_EQ(QString::fromStdString(roomAsk.prompt().options(0).label()),
              QStringLiteral("Forge \u2014 Put two +1/+1 counters on target creature."));
    EXPECT_EQ(QString::fromStdString(roomAsk.prompt().options(1).label()), QStringLiteral("Lost Well \u2014 Scry 2."));
    GameEventStorage forgeEntered;
    pick(a, g2, 0, forgeEntered); // Forge (room 2)
    Server_Card *dungeon = dungeonOf(a);
    ASSERT_NE(dungeon, nullptr);
    EXPECT_EQ(roomOf(dungeon), 2);
    EXPECT_EQ(dungeon->getAnnotation(), QStringLiteral("Room: Forge"));
    Server_Card *forgeOffer = topOfStack(a);
    ASSERT_EQ(arrow(a, forgeOffer, bear), Response::RespOk);
    GameEventStorage forgeRes;
    ASSERT_EQ(resolve(a, forgeOffer, forgeRes), Response::RespOk);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType(QStringLiteral("P1P1"))), 2);

    // 3. Advance to Arena (1) vs Trap (0)
    GameEventStorage g3;
    ASSERT_EQ(resolve(a, put(a, "Test Initiative", ZoneNames::STACK), g3), Response::RespOk);
    GameEventStorage arenaEntered;
    pick(a, g3, 1, arenaEntered); // Arena (room 5)
    EXPECT_EQ(dungeon->getAnnotation(), QStringLiteral("Room: Arena"));
    Server_Card *arenaOffer = topOfStack(a);
    ASSERT_EQ(arrow(a, arenaOffer, oppBear), Response::RespOk);
    GameEventStorage arenaRes;
    ASSERT_EQ(resolve(a, arenaOffer, arenaRes), Response::RespOk);
    bool sawGoad = false;
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.targetCardId == oppBear->getId() && buff.goadedBy == 0) {
            sawGoad = true;
        }
    }
    EXPECT_TRUE(sawGoad);

    // 4. Advance to Catacombs (1) vs Archives (0)
    GameEventStorage g4;
    ASSERT_EQ(resolve(a, put(a, "Test Initiative", ZoneNames::STACK), g4), Response::RespOk);
    GameEventStorage cataEntered;
    pick(a, g4, 1, cataEntered); // Catacombs (room 8)
    EXPECT_EQ(dungeon->getAnnotation(), QStringLiteral("Room: Catacombs"));
    GameEventStorage cataRes;
    ASSERT_EQ(resolve(a, topOfStack(a), cataRes), Response::RespOk);
    EXPECT_EQ(count(a, ZoneNames::TABLE, "Skeleton Token"), 1);

    // 5. Advance to Throne of the Dead Three (single NextRoom -> no branch prompt)
    GameEventStorage g5;
    ASSERT_EQ(resolve(a, put(a, "Test Initiative", ZoneNames::STACK), g5), Response::RespOk);
    EXPECT_EQ(roomOf(dungeon), 9);
    EXPECT_EQ(dungeon->getAnnotation(), QStringLiteral("Room: Throne of the Dead Three"));
    Server_Card *throneOffer = topOfStack(a);
    ASSERT_NE(throneOffer, nullptr);

    const int tableBearsBefore = count(a, ZoneNames::TABLE, "Test Bear");
    GameEventStorage throneAsk;
    ASSERT_EQ(resolve(a, throneOffer, throneAsk), Response::RespOk);
    GameEventStorage throneRes;
    pick(a, throneAsk, 0, throneRes); // picks a Test Bear from top 10
    EXPECT_EQ(count(a, ZoneNames::TABLE, "Test Bear"), tableBearsBefore + 1);
    Server_Card *enteredBear = nullptr;
    for (Server_Card *c : a->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (c->getName() == QLatin1String("Test Bear") && c != bear) {
            enteredBear = c;
            break;
        }
    }
    ASSERT_NE(enteredBear, nullptr);
    EXPECT_EQ(enteredBear->getCounter(enteredBear->counterIdForType(QStringLiteral("P1P1"))), 3);
    bool sawHexproof = false;
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.targetCardId == enteredBear->getId() && buff.addKeywords.contains(QStringLiteral("Hexproof"))) {
            sawHexproof = true;
        }
    }
    EXPECT_TRUE(sawHexproof);

    // CR 704.5t: once Throne of the Dead Three leaves the stack, Undercity is removed and recorded as completed.
    EXPECT_EQ(dungeonOf(a), nullptr);
    EXPECT_EQ(a->getCompletedDungeons(), (QStringList{QStringLiteral("Undercity")}));

    // 6. Entering Undercity again starts a fresh Undercity at Secret Entrance.
    GameEventStorage g6;
    ASSERT_EQ(resolve(a, put(a, "Test Initiative", ZoneNames::STACK), g6), Response::RespOk);
    Server_Card *reentered = dungeonOf(a);
    ASSERT_NE(reentered, nullptr);
    EXPECT_EQ(a->getZones().value(ZoneNames::COMMAND)->getCards().size(), 1);
    EXPECT_EQ(roomOf(reentered), 1);
    EXPECT_EQ(reentered->getAnnotation(), QStringLiteral("Room: Secret Entrance"));
}

TEST_F(InitiativeUndercityTest, AlternateUndercityBranchWellTrapStashArchives)
{
    startGame();
    Server_Player *a = players[0];

    // Enter Undercity -> pick Lost Well (1) -> Scry 2
    GameEventStorage g1;
    ASSERT_EQ(resolve(a, put(a, "Test Initiative", ZoneNames::STACK), g1), Response::RespOk);
    GameEventStorage eAsk;
    ASSERT_EQ(resolve(a, topOfStack(a), eAsk), Response::RespOk);
    GameEventStorage eDone;
    pick(a, eAsk, 0, eDone);

    GameEventStorage g2;
    ASSERT_EQ(resolve(a, put(a, "Test Initiative", ZoneNames::STACK), g2), Response::RespOk);
    GameEventStorage wellEntered;
    pick(a, g2, 1, wellEntered); // Lost Well (room 3)
    EXPECT_EQ(dungeonOf(a)->getAnnotation(), QStringLiteral("Room: Lost Well"));
    GameEventStorage scryAsk;
    ASSERT_EQ(resolve(a, topOfStack(a), scryAsk), Response::RespOk);
    const Event_PromptRequest scryReq = requestOf(scryAsk);
    ASSERT_TRUE(scryReq.has_prompt());
    GameEventStorage scryOrder;
    ASSERT_EQ(answer(a, scryReq.prompt().prompt_id(), {}, scryOrder), Response::RespOk);
    const Event_PromptRequest orderReq = requestOf(scryOrder);
    if (orderReq.has_prompt()) {
        GameEventStorage scryDone;
        ASSERT_EQ(answer(a, orderReq.prompt().prompt_id(), {0, 1}, scryDone), Response::RespOk);
    }

    // Lost Well -> Stash (1) -> Treasure token
    GameEventStorage g3;
    ASSERT_EQ(resolve(a, put(a, "Test Initiative", ZoneNames::STACK), g3), Response::RespOk);
    GameEventStorage stashEntered;
    pick(a, g3, 1, stashEntered); // Stash (room 6)
    EXPECT_EQ(dungeonOf(a)->getAnnotation(), QStringLiteral("Room: Stash"));
    GameEventStorage stashDone;
    ASSERT_EQ(resolve(a, topOfStack(a), stashDone), Response::RespOk);
    EXPECT_EQ(count(a, ZoneNames::TABLE, "Treasure Token"), 1);

    // Also test Trap! on player[1]'s turn
    ASSERT_EQ(nextTurn(a), Response::RespOk);
    Server_Player *b = players[1];
    GameEventStorage b1;
    ASSERT_EQ(resolve(b, put(b, "Test Initiative", ZoneNames::STACK), b1), Response::RespOk);
    GameEventStorage beAsk;
    ASSERT_EQ(resolve(b, topOfStack(b), beAsk), Response::RespOk);
    GameEventStorage beDone;
    pick(b, beAsk, 0, beDone);
    GameEventStorage b2;
    ASSERT_EQ(resolve(b, put(b, "Test Initiative", ZoneNames::STACK), b2), Response::RespOk);
    GameEventStorage bForge;
    pick(b, b2, 0, bForge);
    ASSERT_EQ(arrow(b, topOfStack(b), put(b, "Test Bear", ZoneNames::TABLE)), Response::RespOk);
    GameEventStorage bForgeRes;
    ASSERT_EQ(resolve(b, topOfStack(b), bForgeRes), Response::RespOk);
    GameEventStorage b3;
    ASSERT_EQ(resolve(b, put(b, "Test Initiative", ZoneNames::STACK), b3), Response::RespOk);
    GameEventStorage bTrap;
    pick(b, b3, 0, bTrap); // Trap! (room 4)
    EXPECT_EQ(dungeonOf(b)->getAnnotation(), QStringLiteral("Room: Trap!"));
    ASSERT_EQ(arrowPlayer(b, topOfStack(b), players[2]), Response::RespOk);
    GameEventStorage trapRes;
    ASSERT_EQ(resolve(b, topOfStack(b), trapRes), Response::RespOk);
    EXPECT_EQ(lifeOf(players[2]), 35);

    // Trap! -> Archive (draw 1)
    const int bHandBefore = int(b->getZones().value(ZoneNames::HAND)->getCards().size());
    GameEventStorage b4;
    ASSERT_EQ(resolve(b, put(b, "Test Initiative", ZoneNames::STACK), b4), Response::RespOk);
    EXPECT_EQ(dungeonOf(b)->getAnnotation(), QStringLiteral("Room: Archive"));
    GameEventStorage archRes;
    ASSERT_EQ(resolve(b, topOfStack(b), archRes), Response::RespOk);
    EXPECT_EQ(int(b->getZones().value(ZoneNames::HAND)->getCards().size()), bHandBefore + 1);
}

TEST_F(InitiativeUndercityTest, Cr701_49d_ExistingDungeonAdvancesBeforeNewOne)
{
    startGame();
    Server_Player *a = players[0];

    // Enter Test Crypt via regular Venture (Undercity is restricted, so Test Crypt is the only choice and enters
    // directly).
    GameEventStorage v1;
    ASSERT_EQ(resolve(a, put(a, "Test Venture", ZoneNames::STACK), v1), Response::RespOk);
    ASSERT_NE(dungeonOf(a), nullptr);
    ASSERT_EQ(dungeonOf(a)->getName(), QStringLiteral("Test Crypt"));
    GameEventStorage gateRes;
    ASSERT_EQ(resolve(a, topOfStack(a), gateRes), Response::RespOk);

    // Taking the initiative while in Test Crypt advances Test Crypt rather than replacing it with Undercity.
    GameEventStorage ti;
    ASSERT_EQ(resolve(a, put(a, "Test Initiative", ZoneNames::STACK), ti), Response::RespOk);
    GameEventStorage hallEntered;
    pick(a, ti, 0, hallEntered); // Left Hall of Test Crypt
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::INITIATIVE), 0);
    EXPECT_EQ(dungeonOf(a)->getName(), QStringLiteral("Test Crypt"));
    EXPECT_EQ(dungeonOf(a)->getAnnotation(), QStringLiteral("Room: Left Hall"));

    // Conversely, regular Venture while in Undercity advances Undercity.
    ASSERT_EQ(nextTurn(a), Response::RespOk);
    Server_Player *b = players[1];
    GameEventStorage bTi;
    ASSERT_EQ(resolve(b, put(b, "Test Initiative", ZoneNames::STACK), bTi), Response::RespOk);
    ASSERT_EQ(dungeonOf(b)->getName(), QStringLiteral("Undercity"));
    GameEventStorage beAsk;
    ASSERT_EQ(resolve(b, topOfStack(b), beAsk), Response::RespOk);
    GameEventStorage beDone;
    pick(b, beAsk, 0, beDone);

    GameEventStorage bV;
    ASSERT_EQ(resolve(b, put(b, "Test Venture", ZoneNames::STACK), bV), Response::RespOk);
    GameEventStorage bWell;
    pick(b, bV, 1, bWell);
    EXPECT_EQ(dungeonOf(b)->getName(), QStringLiteral("Undercity"));
    EXPECT_EQ(dungeonOf(b)->getAnnotation(), QStringLiteral("Room: Lost Well"));
}

TEST_F(InitiativeUndercityTest, UpkeepTriggerVenturesIntoUndercity)
{
    startGame();
    Server_Player *a = players[0];
    GameEventStorage initGes;
    game->setDesignationHolder(Command_SetDesignation::INITIATIVE, 0, initGes);

    // Skipping from Untap (0) to Main 1 (3) offers The Initiative upkeep venture trigger for player 0.
    ASSERT_EQ(setPhase(a, 0), Response::RespOk);
    ASSERT_EQ(setPhase(a, 3), Response::RespOk);
    Server_Card *offer = topOfStack(a);
    ASSERT_NE(offer, nullptr);
    EXPECT_TRUE(offer->isOfferedTrigger());
    EXPECT_EQ(offer->getName(), QStringLiteral("The Initiative"));
    EXPECT_EQ(offer->getOfferedTriggerSvar(), effecthandlers::kInitiativeUpkeepSvar);

    // QueryValidTargets reports NO_TARGETS cleanly.
    Command_QueryValidTargets vtCmd;
    vtCmd.set_card_id(offer->getId());
    ResponseContainer rc(0);
    GameEventStorage vtGes;
    ASSERT_EQ(a->cmdQueryValidTargets(vtCmd, rc, vtGes), Response::RespOk);
    ASSERT_NE(rc.getResponseExtension(), nullptr);

    // Resolving the upkeep offer enters Undercity room 1 (Secret Entrance).
    GameEventStorage resGes;
    ASSERT_EQ(resolve(a, offer, resGes), Response::RespOk);
    Server_Card *dungeon = dungeonOf(a);
    ASSERT_NE(dungeon, nullptr);
    EXPECT_EQ(dungeon->getName(), QStringLiteral("Undercity"));
    EXPECT_EQ(roomOf(dungeon), 1);

    // Non-holder player 1 upkeep does NOT offer an initiative trigger.
    ASSERT_EQ(nextTurn(a), Response::RespOk);
    ASSERT_EQ(setPhase(players[1], 1), Response::RespOk);
    EXPECT_EQ(topOfStack(players[1]), nullptr);
}

TEST_F(InitiativeUndercityTest, CombatDamageStealOffersOnceAndUndoWithdraws)
{
    startGame();
    Server_Player *a = players[0];
    GameEventStorage initGes;
    game->setDesignationHolder(Command_SetDesignation::INITIATIVE, 1, initGes);

    Server_Card *bear1 = put(a, "Test Bear", ZoneNames::TABLE);
    Server_Card *bear2 = put(a, "Test Bear", ZoneNames::TABLE);
    game->setActivePhase(combat::DECLARE_ATTACKERS_PHASE);
    ASSERT_EQ(declare(a, bear1, 1), Response::RespOk);
    ASSERT_EQ(declare(a, bear2, 1), Response::RespOk);
    ASSERT_EQ(confirmCombat(a), Response::RespOk);
    game->setActivePhase(combat::DECLARE_BLOCKERS_PHASE);
    ASSERT_EQ(confirmBlocks(players[1]), Response::RespOk);

    CombatAssignment a1;
    a1.set_source_player_id(0);
    a1.set_source_card_id(bear1->getId());
    a1.set_target_player_id(1);
    a1.set_amount(2);
    CombatAssignment a2;
    a2.set_source_player_id(0);
    a2.set_source_card_id(bear2->getId());
    a2.set_target_player_id(1);
    a2.set_amount(2);
    ASSERT_EQ(dealCombat(a, {a1, a2}), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), 36);

    // Two unblocked attackers dealing combat damage produce ONE steal offer on player 0's stack.
    EXPECT_EQ(count(a, ZoneNames::STACK, "The Initiative"), 1);
    Server_Card *stealOffer = topOfStack(a);
    ASSERT_NE(stealOffer, nullptr);
    EXPECT_EQ(stealOffer->getOfferedTriggerSvar(), effecthandlers::kInitiativeStealSvar);

    // Undo of combat damage withdraws the steal offer.
    ASSERT_EQ(undoResolve(a), Response::RespOk);
    EXPECT_EQ(count(a, ZoneNames::STACK, "The Initiative"), 0);
    EXPECT_EQ(lifeOf(players[1]), 40);

    // Re-deal and resolve the steal offer -> initiative transfers to player 0 and enters Undercity.
    ASSERT_EQ(dealCombat(a, {a1, a2}), Response::RespOk);
    stealOffer = topOfStack(a);
    ASSERT_NE(stealOffer, nullptr);
    GameEventStorage stealRes;
    ASSERT_EQ(resolve(a, stealOffer, stealRes), Response::RespOk);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::INITIATIVE), 0);
    Server_Card *dungeon = dungeonOf(a);
    ASSERT_NE(dungeon, nullptr);
    EXPECT_EQ(dungeon->getName(), QStringLiteral("Undercity"));
    EXPECT_EQ(roomOf(dungeon), 1);
}

TEST_F(InitiativeUndercityTest, DungeonsCompletedCountExprParsing)
{
    rules::BoardView board;
    board.completedDungeons = QStringList{QStringLiteral("Undercity"), QStringLiteral("Undercity"),
                                          QStringLiteral("Lost Mine of Phandelver")};

    const auto eval = [&](const QString &expr, int expected) {
        const rules::CountExpr parsed = rules::CountExpr::parse(expr, {});
        ASSERT_TRUE(parsed.isSupported()) << expr.toStdString();
        const auto out = parsed.evaluate(board);
        ASSERT_TRUE(out.has_value()) << expr.toStdString();
        EXPECT_EQ(*out, expected) << expr.toStdString();
    };

    eval(QStringLiteral("DungeonsCompleted$Amount"), 3);
    eval(QStringLiteral("DungeonsCompleted$DifferentCardNames"), 2);
    eval(QStringLiteral("DungeonsCompleted$DifferentCardNames/Twice"), 4);
    eval(QStringLiteral("DungeonsCompleted$Valid Card.namedUndercity"), 2);
    eval(QStringLiteral("DungeonsCompleted$Valid Card.namedLost Mine of Phandelver"), 1);
    eval(QStringLiteral("DungeonsCompleted$Valid Card.namedDungeon of the Mad Mage"), 0);

    EXPECT_FALSE(rules::CountExpr::parse(QStringLiteral("DungeonsCompleted$Unsupported"), {}).isSupported());
}

TEST_F(InitiativeUndercityTest, Cr704_5t_CompletionSbaAndDungeonsCompletedConditions)
{
    startGame();
    Server_Player *a = players[0];
    Server_Card *bear = put(a, "Test Bear", ZoneNames::TABLE);
    Server_Card *lord = put(a, "Test Dungeon Lord", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(lord, nullptr);
    GameEventStorage sbaGes;
    game->recomputeStatics(sbaGes);
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));

    // 1. Enter Test Crypt (Gate -> Left Hall -> Vault) and resolve Gate + Left Hall.
    GameEventStorage v1;
    ASSERT_EQ(resolve(a, put(a, "Test Venture", ZoneNames::STACK), v1), Response::RespOk);
    GameEventStorage gateRes;
    ASSERT_EQ(resolve(a, topOfStack(a), gateRes), Response::RespOk);

    GameEventStorage v2;
    ASSERT_EQ(resolve(a, put(a, "Test Venture", ZoneNames::STACK), v2), Response::RespOk);
    GameEventStorage leftEntered;
    pick(a, v2, 0, leftEntered);
    GameEventStorage leftRes;
    ASSERT_EQ(resolve(a, topOfStack(a), leftRes), Response::RespOk);

    // 2. Reach bottom room (Vault) WITHOUT resolving its trigger yet: Test Crypt stays in COMMAND per CR 704.5t.
    GameEventStorage v3;
    ASSERT_EQ(resolve(a, put(a, "Test Venture", ZoneNames::STACK), v3), Response::RespOk);
    Server_Card *vaultOffer = topOfStack(a);
    ASSERT_NE(vaultOffer, nullptr);
    ASSERT_NE(dungeonOf(a), nullptr);
    EXPECT_EQ(dungeonOf(a)->getName(), QStringLiteral("Test Crypt"));
    EXPECT_EQ(roomOf(dungeonOf(a)), 4);
    EXPECT_TRUE(a->getCompletedDungeons().isEmpty());

    // BranchConditionSVar$ X is still 0 (false branch: gain 1 life) and lord does not buff yet.
    const int lifeBefore = lifeOf(a);
    GameEventStorage branchFalse;
    ASSERT_EQ(resolve(a, put(a, "Test Dungeon Branch", ZoneNames::STACK), branchFalse), Response::RespOk);
    EXPECT_EQ(lifeOf(a), lifeBefore + 1);
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));

    // 3. Resolve Vault trigger: CR 704.5t moves Test Crypt out of COMMAND, records completion, and enables buffs.
    GameEventStorage vaultRes;
    ASSERT_EQ(resolve(a, vaultOffer, vaultRes), Response::RespOk);
    game->recomputeStatics(sbaGes);
    EXPECT_EQ(dungeonOf(a), nullptr);
    EXPECT_EQ(a->getCompletedDungeons(), (QStringList{QStringLiteral("Test Crypt")}));
    EXPECT_EQ(bear->getPT(), QStringLiteral("3/3"));
    bool sawDoneProp = false;
    for (const auto *item : vaultRes.getGameEventList()) {
        if (item->getGameEvent().HasExtension(Event_PlayerPropertiesChanged::ext)) {
            const auto &props =
                item->getGameEvent().GetExtension(Event_PlayerPropertiesChanged::ext).player_properties();
            if (props.has_dungeons_completed_count()) {
                EXPECT_EQ(props.dungeons_completed_count(), 1u);
                ASSERT_EQ(props.completed_dungeons_size(), 1);
                EXPECT_EQ(props.completed_dungeons(0), "Test Crypt");
                sawDoneProp = true;
            }
        }
    }
    EXPECT_TRUE(sawDoneProp);
    ServerInfo_Player infoSnap;
    a->getInfo(&infoSnap, a, true, false);
    EXPECT_EQ(infoSnap.properties().dungeons_completed_count(), 1u);
    ASSERT_EQ(infoSnap.properties().completed_dungeons_size(), 1);
    EXPECT_EQ(infoSnap.properties().completed_dungeons(0), "Test Crypt");

    const int lifeMid = lifeOf(a);
    GameEventStorage branchTrue;
    ASSERT_EQ(resolve(a, put(a, "Test Dungeon Branch", ZoneNames::STACK), branchTrue), Response::RespOk);
    EXPECT_EQ(lifeOf(a), lifeMid + 2);

    // 4. Undo branchTrue then undo Vault resolution.
    ASSERT_EQ(undoResolve(a), Response::RespOk); // undo Test Dungeon Branch (true)
    EXPECT_EQ(lifeOf(a), lifeMid);
    ASSERT_EQ(undoResolve(a), Response::RespOk); // undo Vault resolution
    game->recomputeStatics(sbaGes);
    Server_Card *restored = dungeonOf(a);
    ASSERT_NE(restored, nullptr);
    EXPECT_EQ(restored->getName(), QStringLiteral("Test Crypt"));
    EXPECT_EQ(roomOf(restored), 4);
    EXPECT_TRUE(a->getCompletedDungeons().isEmpty());
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));
    ASSERT_NE(topOfStack(a), nullptr);
}

TEST_F(InitiativeUndercityTest, TakeInitiativeWithDefinedTargetedVenturesForTargetPlayer)
{
    startGame();
    Server_Player *a = players[0];
    Server_Player *b = players[1];

    // 1. Player A resolves TakeInitiative | Defined$ Targeted targeting player B while nobody holds it.
    Server_Card *firstSpell = put(a, "Test Targeted Initiative", ZoneNames::STACK);
    ASSERT_EQ(arrowPlayer(a, firstSpell, b), Response::RespOk);
    GameEventStorage firstRes;
    ASSERT_EQ(resolve(a, firstSpell, firstRes), Response::RespOk);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::INITIATIVE), b->getPlayerId());
    EXPECT_EQ(dungeonOf(a), nullptr);
    ASSERT_NE(dungeonOf(b), nullptr);
    EXPECT_EQ(dungeonOf(b)->getName(), QStringLiteral("Undercity"));
    EXPECT_EQ(roomOf(dungeonOf(b)), 1);

    // Undo reverts both the initiative holder and B's newly entered Undercity.
    ASSERT_EQ(undoResolve(a), Response::RespOk);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::INITIATIVE), -1);
    EXPECT_EQ(dungeonOf(b), nullptr);

    // 2. Re-resolve targeting B (undo already restored the targeting arrow), clear Secret Entrance offer, then target B
    // a second time so the branch prompt is sent to B (not A).
    firstSpell = topOfStack(a);
    ASSERT_NE(firstSpell, nullptr);
    GameEventStorage reRes;
    ASSERT_EQ(resolve(a, firstSpell, reRes), Response::RespOk);
    GameEventStorage bEntAsk;
    ASSERT_EQ(resolve(b, topOfStack(b), bEntAsk), Response::RespOk);
    GameEventStorage bEntDone;
    pick(b, bEntAsk, 0, bEntDone);

    Server_Card *secondSpell = put(a, "Test Targeted Initiative", ZoneNames::STACK);
    ASSERT_EQ(arrowPlayer(a, secondSpell, b), Response::RespOk);
    GameEventStorage askBranch;
    ASSERT_EQ(resolve(a, secondSpell, askBranch), Response::RespOk);
    const Event_PromptRequest req = requestOf(askBranch);
    ASSERT_TRUE(req.has_prompt());
    EXPECT_EQ(req.prompt().responder_player_id(), b->getPlayerId());

    GameEventStorage picked;
    pick(b, askBranch, 1, picked); // Lost Well
    ASSERT_NE(dungeonOf(b), nullptr);
    EXPECT_EQ(dungeonOf(b)->getAnnotation(), QStringLiteral("Room: Lost Well"));

    // Undo reverts B's room back to Secret Entrance.
    ASSERT_EQ(undoResolve(a), Response::RespOk);
    ASSERT_NE(dungeonOf(b), nullptr);
    EXPECT_EQ(roomOf(dungeonOf(b)), 1);
    EXPECT_EQ(dungeonOf(b)->getAnnotation(), QStringLiteral("Room: Secret Entrance"));
}

TEST_F(InitiativeUndercityTest, MonarchCombatDamageStealOffersOnceAndUndoWithdraws)
{
    startGame();
    Server_Player *a = players[0];
    Server_Player *b = players[1];
    GameEventStorage desigGes;
    game->setDesignationHolder(Command_SetDesignation::MONARCH, b->getPlayerId(), desigGes);
    game->setDesignationHolder(Command_SetDesignation::INITIATIVE, b->getPlayerId(), desigGes);

    Server_Card *bear1 = put(a, "Test Bear", ZoneNames::TABLE);
    Server_Card *bear2 = put(a, "Test Bear", ZoneNames::TABLE);
    game->setActivePhase(combat::DECLARE_ATTACKERS_PHASE);
    ASSERT_EQ(declare(a, bear1, b->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(a, bear2, b->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirmCombat(a), Response::RespOk);
    game->setActivePhase(combat::DECLARE_BLOCKERS_PHASE);
    ASSERT_EQ(confirmBlocks(b), Response::RespOk);

    CombatAssignment a1;
    a1.set_source_player_id(0);
    a1.set_source_card_id(bear1->getId());
    a1.set_target_player_id(1);
    a1.set_amount(2);
    CombatAssignment a2;
    a2.set_source_player_id(0);
    a2.set_source_card_id(bear2->getId());
    a2.set_target_player_id(1);
    a2.set_amount(2);
    ASSERT_EQ(dealCombat(a, {a1, a2}), Response::RespOk);

    EXPECT_EQ(count(a, ZoneNames::STACK, "The Monarch"), 1);
    EXPECT_EQ(count(a, ZoneNames::STACK, "The Initiative"), 1);

    // Undo withdraws both combat steal offers.
    ASSERT_EQ(undoResolve(a), Response::RespOk);
    EXPECT_EQ(count(a, ZoneNames::STACK, "The Monarch"), 0);
    EXPECT_EQ(count(a, ZoneNames::STACK, "The Initiative"), 0);

    // Re-deal and resolve "The Monarch" offer -> transfers Monarch to player A.
    ASSERT_EQ(dealCombat(a, {a1, a2}), Response::RespOk);
    Server_Card *monarchOffer = nullptr;
    for (Server_Card *c : a->getZones().value(ZoneNames::STACK)->getCards()) {
        if (c && c->getOfferedTriggerSvar() == effecthandlers::kMonarchStealSvar) {
            monarchOffer = c;
            break;
        }
    }
    ASSERT_NE(monarchOffer, nullptr);
    GameEventStorage stealRes;
    ASSERT_EQ(resolve(a, monarchOffer, stealRes), Response::RespOk);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::MONARCH), a->getPlayerId());
}

TEST_F(InitiativeUndercityTest, BecomeMonarchResolvesWithoutCommanderRulesAndUndoRestoresTheHolder)
{
    startGame(/*commanderRules=*/false);
    Server_Player *a = players[0];
    Server_Player *b = players[1];
    GameEventStorage setup;
    game->setDesignationHolder(Command_SetDesignation::MONARCH, b->getPlayerId(), setup);

    Server_Card *spell = put(a, "Test Crown", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(a, spell, ges), Response::RespOk);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::MONARCH), a->getPlayerId());

    ASSERT_EQ(undoResolve(a), Response::RespOk);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::MONARCH), b->getPlayerId());
}

TEST_F(InitiativeUndercityTest, TakeInitiativeResolvesWithoutCommanderRulesAndUndoRestoresTheHolder)
{
    startGame(/*commanderRules=*/false);
    Server_Player *a = players[0];
    Server_Player *b = players[1];
    GameEventStorage setup;
    game->setDesignationHolder(Command_SetDesignation::INITIATIVE, b->getPlayerId(), setup);

    Server_Card *spell = put(a, "Test Initiative", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(a, spell, ges), Response::RespOk);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::INITIATIVE), a->getPlayerId());
    // No command zone without Commander rules, so no dungeon token was made: that part stays manual.
    EXPECT_EQ(topOfStack(a), nullptr);

    ASSERT_EQ(undoResolve(a), Response::RespOk);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::INITIATIVE), b->getPlayerId());
}

TEST_F(InitiativeUndercityTest, PlayerPropertiesCarryDesignationsWithoutCommanderRules)
{
    startGame(/*commanderRules=*/false);
    Server_Player *a = players[0];
    Server_Player *b = players[1];
    GameEventStorage ges;
    game->setDesignationHolder(Command_SetDesignation::MONARCH, a->getPlayerId(), ges);
    game->setDesignationHolder(Command_SetDesignation::INITIATIVE, b->getPlayerId(), ges);
    a->addCompletedDungeon(QStringLiteral("Undercity"));

    ServerInfo_PlayerProperties propsA;
    a->getProperties(propsA, /*withUserInfo=*/false);
    EXPECT_TRUE(propsA.monarch());
    EXPECT_FALSE(propsA.initiative());
    EXPECT_EQ(propsA.dungeons_completed_count(), 1u);
    ASSERT_EQ(propsA.completed_dungeons_size(), 1);
    EXPECT_EQ(QString::fromStdString(propsA.completed_dungeons(0)), QStringLiteral("Undercity"));

    ServerInfo_PlayerProperties propsB;
    b->getProperties(propsB, /*withUserInfo=*/false);
    EXPECT_FALSE(propsB.monarch());
    EXPECT_TRUE(propsB.initiative());
    EXPECT_EQ(propsB.dungeons_completed_count(), 0u);
}

TEST_F(InitiativeUndercityTest, InitiativeUpkeepOfferAppearsWithoutCommanderRules)
{
    startGame(/*commanderRules=*/false);
    Server_Player *a = players[0];
    GameEventStorage initGes;
    game->setDesignationHolder(Command_SetDesignation::INITIATIVE, a->getPlayerId(), initGes);

    // Skipping from Untap (0) to Main 1 (3) offers The Initiative upkeep venture trigger for player 0.
    ASSERT_EQ(setPhase(a, 0), Response::RespOk);
    ASSERT_EQ(setPhase(a, 3), Response::RespOk);
    Server_Card *offer = topOfStack(a);
    ASSERT_NE(offer, nullptr);
    EXPECT_TRUE(offer->isOfferedTrigger());
    EXPECT_EQ(offer->getName(), QStringLiteral("The Initiative"));
    EXPECT_EQ(offer->getOfferedTriggerSvar(), effecthandlers::kInitiativeUpkeepSvar);
}

TEST_F(InitiativeUndercityTest, MonarchCombatStealOfferAppearsWithoutCommanderRules)
{
    startGame(/*commanderRules=*/false);
    Server_Player *a = players[0];
    Server_Player *b = players[1];
    GameEventStorage desigGes;
    game->setDesignationHolder(Command_SetDesignation::MONARCH, b->getPlayerId(), desigGes);

    Server_Card *bear = put(a, "Test Bear", ZoneNames::TABLE);
    game->setActivePhase(combat::DECLARE_ATTACKERS_PHASE);
    ASSERT_EQ(declare(a, bear, b->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirmCombat(a), Response::RespOk);
    game->setActivePhase(combat::DECLARE_BLOCKERS_PHASE);
    ASSERT_EQ(confirmBlocks(b), Response::RespOk);

    CombatAssignment hit;
    hit.set_source_player_id(0);
    hit.set_source_card_id(bear->getId());
    hit.set_target_player_id(1);
    hit.set_amount(2);
    ASSERT_EQ(dealCombat(a, {hit}), Response::RespOk);

    EXPECT_EQ(count(a, ZoneNames::STACK, "The Monarch"), 1);
}

} // namespace
