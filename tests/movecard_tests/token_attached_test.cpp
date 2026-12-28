/** @file token_attached_test.cpp
 *  @brief TOKEN-ATTACHED: a Token link with AttachedTo$ makes an Aura (Role) token already attached to its host: a
 *         targeted spell, an enters trigger naming Self, up to one target, a second Role, an illegal host, undo and the
 *         attachment a reconnecting client is told. Scripts are inline; Forge Role token shapes.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_sba.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

// The RNG hook is the engine's global one (libcockatrice_rng): RNG_Abstract *rng = nullptr; is pointed at the
// fixed LowestRng below in each fixture's SetUp.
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
    {"wicked",
     "Name:Test Wicked Spell\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ Token | TokenScript$ role_wicked | TokenOwner$ You | AttachedTo$ Targeted | ValidTgts$ Creature | "
     "TgtPrompt$ Select target creature\n"},
    {"monster",
     "Name:Test Monster Spell\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ Token | TokenScript$ role_monster | TokenOwner$ You | AttachedTo$ Targeted | ValidTgts$ Creature | "
     "TgtPrompt$ Select target creature\n"},
    {"hammer",
     "Name:Test Hammer\nManaCost:2\nTypes:Artifact Equipment\nK:Equip:3\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigToken | "
     "TriggerDescription$ When CARDNAME enters, create a token, then attach CARDNAME to it.\n"
     "SVar:TrigToken:DB$ Token | TokenScript$ tok_soldier | RememberTokens$ True | SubAbility$ DBAttach\n"
     "SVar:DBAttach:DB$ Attach | Defined$ Remembered | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"squire",
     "Name:Test Squire\nManaCost:2\nTypes:Creature Human\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigToken | "
     "TriggerDescription$ When CARDNAME enters, create a shield token and attach it to CARDNAME.\n"
     "SVar:TrigToken:DB$ Token | TokenScript$ tok_shield | RememberTokens$ True | SubAbility$ DBAttach\n"
     "SVar:DBAttach:DB$ Attach | Object$ Remembered | Defined$ Self | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"optional", "Name:Test Optional Role\nManaCost:1 B\nTypes:Sorcery\n"
                 "A:SP$ Token | TokenScript$ role_wicked | TokenOwner$ You | AttachedTo$ ThisTargetedCard | "
                 "ValidTgts$ Creature.YouCtrl | TargetMin$ 0 | TargetMax$ 1\n"},
    {"landrole",
     "Name:Test Land Role\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ Token | TokenScript$ role_land | TokenOwner$ You | AttachedTo$ Targeted | ValidTgts$ Creature\n"},
    {"troll",
     "Name:Test Troll\nManaCost:3 R\nTypes:Creature Troll\nPT:3/3\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigToken | "
     "TriggerDescription$ When CARDNAME enters, create a Monster Role token attached to it.\n"
     "SVar:TrigToken:DB$ Token | TokenScript$ role_monster | AttachedTo$ Self\n"},
    {"rememberrole",
     "Name:Test Remembered Role\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ Token | TokenScript$ role_wicked | TokenOwner$ You | AttachedTo$ Targeted | ValidTgts$ Creature | "
     "RememberTokens$ True | SubAbility$ DBGain\n"
     "SVar:DBGain:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 2 | "
     "SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"livingweapon", "Name:Test Living Weapon\nManaCost:2\nTypes:Artifact Equipment\nK:Living Weapon\nK:Equip:1\n"
                     "S:Mode$ Continuous | Affected$ Creature.EquippedBy | AddPower$ 1 | AddToughness$ 1\n"},
    {"steal", "Name:Test Steal\nManaCost:1 U\nTypes:Sorcery\nA:SP$ GainControl | ValidTgts$ Artifact | "
              "TgtPrompt$ Select target artifact\n"},
    {"remember",
     "Name:Test Remember Role\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ ChooseCard | Choices$ Creature | Mandatory$ True | RememberChosen$ True | SubAbility$ DBToken | "
     "SpellDescription$ Choose a creature, then create a Wicked Role attached to it.\n"
     "SVar:DBToken:DB$ Token | TokenScript$ role_wicked | AttachedTo$ Remembered\n"},
    {"valid", "Name:Test Valid Role\nManaCost:1 B\nTypes:Sorcery\n"
              "A:SP$ Token | TokenScript$ role_wicked | AttachedTo$ Valid Creature | "
              "SpellDescription$ Create a Wicked Role attached to the only creature.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Wicked Spell", "Test Remembered Role", "Test Optional Role", "Test Land Role",
                             "Test Troll", "Test Bear", "Test Monster Spell", "Test Hammer", "Test Squire",
                             "Test Remember Role", "Test Valid Role", "Test Living Weapon", "Test Steal"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TokenAttachedTest : public ::testing::Test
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
        for (const char *role : {"role_wicked", "role_monster"}) {
            server.library.addTokenScript(role,
                                          QStringLiteral("Name:%1\nManaCost:no cost\nTypes:Enchantment Aura Role\n"
                                                         "K:Enchant:Creature\n"
                                                         "S:Mode$ Continuous | Affected$ Creature.EnchantedBy | "
                                                         "AddPower$ 1 | AddToughness$ 1\n")
                                              .arg(QString::fromLatin1(role)));
        }
        server.library.addTokenScript("tok_soldier",
                                      "Name:Soldier\nManaCost:no cost\nTypes:Creature Soldier\nPT:1/1\n");
        server.library.addTokenScript("tok_shield",
                                      "Name:Shield\nManaCost:no cost\nTypes:Artifact Equipment\nK:Equip:1\n");
        server.library.addTokenScript("role_land", "Name:Land Role\nManaCost:no cost\nTypes:Enchantment Aura Role\n"
                                                   "K:Enchant:Land\n");
        // Forge's Germ token: black 0/0, so only the Equipment's bonus keeps it alive.
        server.library.addTokenScript("b_0_0_phyrexian_germ",
                                      "Name:Phyrexian Germ Token\nManaCost:no cost\nColors:black\n"
                                      "Types:Creature Phyrexian Germ\nPT:0/0\n");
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

    /// Casts @p spell at @p target (or at nothing): puts it on the stack with an arrow and resolves it.
    Response::ResponseCode castAt(Server_Player *caster, const QString &spell, Server_Card *target)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        if (target) {
            EXPECT_EQ(arrow(caster, onStack, target), Response::RespOk);
        }
        return resolve(caster, onStack);
    }

    /// Enters a card from hand onto @p controller's battlefield by a move, as a client would (the controller is the
    /// player it enters under, the mover when null), and returns it.
    Server_Card *enter(Server_Player *player, const QString &name, Server_Player *controller = nullptr)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        Server_Player *to = controller ? controller : player;
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return to->getZones().value(ZoneNames::TABLE)->getCard(card->getId());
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

    /// The Role tokens (any token script starting `role_`) on @p player's battlefield.
    static QList<Server_Card *> roles(Server_Player *player)
    {
        QList<Server_Card *> out;
        for (Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            if (card->getTokenScript().startsWith(QLatin1String("role_"))) {
                out.append(card);
            }
        }
        return out;
    }

    /// The Phyrexian Germ tokens on @p player's battlefield.
    static QList<Server_Card *> germs(Server_Player *player)
    {
        QList<Server_Card *> out;
        for (Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            if (card->getTokenScript() == QLatin1String("b_0_0_phyrexian_germ")) {
                out.append(card);
            }
        }
        return out;
    }

    QList<SbaFinding> sbasOfKind(SbaFinding::Kind kind)
    {
        QList<SbaFinding> out;
        for (const SbaFinding &finding : computeAdvisorySbas(game, server.library)) {
            if (finding.kind == kind) {
                out.append(finding);
            }
        }
        return out;
    }

    /// What a client joining (or rejoining) the game is told about @p card.
    static ServerInfo_Card reported(Server_Card *card)
    {
        ServerInfo_Card info;
        card->getInfo(&info);
        return info;
    }
};

TEST_F(TokenAttachedTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    for (const char *line :
         {"DB$ Token | TokenScript$ role_wicked | TokenOwner$ You | AttachedTo$ Targeted | ValidTgts$ Creature",
          "DB$ Token | TokenScript$ role_wicked | AttachedTo$ ThisTargetedCard | ValidTgts$ Creature.YouCtrl | "
          "TargetMin$ 0 | TargetMax$ 1",
          "DB$ Token | TokenScript$ role_monster | AttachedTo$ Self",
          "DB$ Token | TokenScript$ role_wicked | AttachedTo$ Remembered",
          "DB$ Token | TokenScript$ role_wicked | AttachedTo$ Valid Creature"}) {
        EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(line)), QStringList{}) << line;
    }
    // Several hosts, a host that isn't found when the token is made, a target nothing reads, and a token that is also
    // tapped or attacking stay manual. A trigger's card needs a trigger that hands one over.
    for (const char *line : {"DB$ Token | TokenScript$ role_wicked | AttachedTo$ Targeted",
                             "DB$ Token | TokenScript$ role_wicked | AttachedTo$ Self | ValidTgts$ Creature",
                             "DB$ Token | TokenScript$ role_wicked | ValidTgts$ Creature",
                             "DB$ Token | TokenScript$ role_wicked | AttachedTo$ Self | TokenTapped$ True",
                             "DB$ Token | TokenScript$ role_wicked | AttachedTo$ TriggeredCardLKICopy",
                             "DB$ Token | TokenScript$ role_wicked | AttachedTo$ Targeted | ValidTgts$ Creature | "
                             "TargetMax$ 2"}) {
        EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(line)).isEmpty()) << line;
    }
    EXPECT_NE(EffectHandlerRegistry::instance().findFamily(QStringLiteral("TokenAttached")), nullptr);
}

TEST_F(TokenAttachedTest, ASpellMakesTheRoleAttachedToItsTargetAndUndoRemovesIt)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(castAt(players[0], "Test Wicked Spell", bear), Response::RespOk);
    const QList<Server_Card *> made = roles(players[0]);
    ASSERT_EQ(made.size(), 1);
    EXPECT_EQ(made.first()->getParentCard(), bear) << "the token enters already attached";
    EXPECT_EQ(bear->getAttachedCards(), QList<Server_Card *>{made.first()});
    EXPECT_TRUE(sbasOfKind(SbaFinding::UnattachedAura).isEmpty());

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(roles(players[0]).isEmpty());
    EXPECT_TRUE(bear->getAttachedCards().isEmpty());
}

TEST_F(TokenAttachedTest, ARememberedAttachedTokenIsReadByTheNextLink)
{
    EXPECT_EQ(rules::checkAbilityLink(rules::ScriptAbility::parse(
                  "DB$ Token | TokenScript$ role_monster | AttachedTo$ Targeted | ValidTgts$ Creature.YouCtrl | "
                  "RememberTokens$ True")),
              QStringList{});
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(castAt(players[0], "Test Remembered Role", bear), Response::RespOk);
    const QList<Server_Card *> made = roles(players[0]);
    ASSERT_EQ(made.size(), 1);
    EXPECT_EQ(made.first()->getParentCard(), bear);
    EXPECT_EQ(made.first()->getCounter(made.first()->counterIdForType("+1/+1")), 2)
        << "the next link finds the remembered token";
}

TEST_F(TokenAttachedTest, TheAttachmentIsWhatAReconnectingClientIsTold)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(castAt(players[0], "Test Wicked Spell", bear), Response::RespOk);
    ASSERT_EQ(roles(players[0]).size(), 1);
    Server_Card *role = roles(players[0]).first();
    EXPECT_EQ(role->getParentCard(), bear);

    ResponseContainer joined(1);
    game->createGameJoinedEvent(players[0], joined, true);
    const ServerInfo_Card info = reported(role);
    EXPECT_EQ(info.attach_card_id(), bear->getId());
    EXPECT_EQ(info.attach_player_id(), players[0]->getPlayerId());
    EXPECT_EQ(role->getParentCard(), bear) << "a reconnect changes nothing server side";

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(roles(players[0]).isEmpty());
    EXPECT_TRUE(bear->getAttachedCards().isEmpty());
    // Undo puts the spell back on the stack with its arrow to the bear, so resolving it again makes the Role again.
    const QList<Server_Card *> stack = players[0]->getZones().value(ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1);
    ASSERT_EQ(resolve(players[0], stack.first()), Response::RespOk);
    EXPECT_EQ(roles(players[0]).size(), 1) << "undo leaves no stale Role that blocks making it again";
    EXPECT_EQ(roles(players[0]).first()->getParentCard(), bear);
}

TEST_F(TokenAttachedTest, AnEntersTriggerAttachesTheRoleToItsOwnSource)
{
    startGame();
    Server_Card *troll = enter(players[0], "Test Troll");
    ASSERT_NE(troll, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    ASSERT_EQ(roles(players[0]).size(), 1);
    EXPECT_EQ(roles(players[0]).first()->getParentCard(), troll);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(roles(players[0]).isEmpty());
}

TEST_F(TokenAttachedTest, UpToOneTargetMakesNothingWhenNoneIsChosen)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    (void)castAt(players[0], "Test Optional Role", nullptr);
    EXPECT_TRUE(roles(players[0]).isEmpty());
    ASSERT_EQ(castAt(players[0], "Test Optional Role", bear), Response::RespOk);
    ASSERT_EQ(roles(players[0]).size(), 1);
    EXPECT_EQ(roles(players[0]).first()->getParentCard(), bear);
}

TEST_F(TokenAttachedTest, ASecondRoleFromTheSamePlayerReplacesTheOlderOneAndUndoBringsItBack)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(castAt(players[0], "Test Wicked Spell", bear), Response::RespOk);
    ASSERT_EQ(roles(players[0]).size(), 1);
    ASSERT_EQ(castAt(players[0], "Test Monster Spell", bear), Response::RespOk); // another Role subtype
    ASSERT_EQ(roles(players[0]).size(), 1) << "303.7: the older Role went to the graveyard";
    EXPECT_EQ(roles(players[0]).first()->getTokenScript(), QStringLiteral("role_monster"));
    EXPECT_EQ(bear->getAttachedCards().size(), 1);

    ResponseContainer joined(1);
    game->createGameJoinedEvent(players[0], joined, true);
    EXPECT_EQ(reported(roles(players[0]).first()).attach_card_id(), bear->getId());

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(roles(players[0]).size(), 1);
    EXPECT_EQ(roles(players[0]).first()->getTokenScript(), QStringLiteral("role_wicked"))
        << "undo makes the old Role again";
    EXPECT_EQ(roles(players[0]).first()->getParentCard(), bear);
    EXPECT_EQ(bear->getAttachedCards().size(), 1);
}

TEST_F(TokenAttachedTest, ANewRoleLeftUnattachedKeepsTheOlderRole)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(castAt(players[0], "Test Wicked Spell", bear), Response::RespOk);
    Server_Card *older = roles(players[0]).first();
    ASSERT_EQ(castAt(players[0], "Test Land Role", bear), Response::RespOk); // Enchant:Land: not attached
    EXPECT_EQ(roles(players[0]).size(), 2);
    EXPECT_EQ(older->getParentCard(), bear) << "303.7 needs both Roles on the permanent";
    EXPECT_EQ(bear->getAttachedCards().size(), 1);
}

TEST_F(TokenAttachedTest, ARoleFromAnotherPlayerStaysOnTheHost)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(castAt(players[0], "Test Wicked Spell", bear), Response::RespOk);
    ASSERT_EQ(castAt(players[1], "Test Wicked Spell", bear), Response::RespOk);
    EXPECT_EQ(roles(players[0]).size(), 1);
    EXPECT_EQ(roles(players[1]).size(), 1);
    EXPECT_EQ(bear->getAttachedCards().size(), 2);
}

TEST_F(TokenAttachedTest, AnEquipmentGoesOntoTheTokenItMakes)
{
    startGame();
    Server_Card *hammer = enter(players[0], "Test Hammer");
    ASSERT_NE(hammer, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    Server_Card *soldier = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (card->getTokenScript() == QLatin1String("tok_soldier")) {
            soldier = card;
        }
    }
    ASSERT_NE(soldier, nullptr);
    EXPECT_EQ(hammer->getParentCard(), soldier);

    ResponseContainer joined(1);
    game->createGameJoinedEvent(players[0], joined, true);
    EXPECT_EQ(reported(hammer).attach_card_id(), soldier->getId());

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(hammer->getParentCard(), nullptr);
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        EXPECT_NE(card->getTokenScript(), QStringLiteral("tok_soldier"));
    }
}

TEST_F(TokenAttachedTest, ATokenGoesOntoThePermanentThatMadeIt)
{
    startGame();
    Server_Card *squire = enter(players[0], "Test Squire");
    ASSERT_NE(squire, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    ASSERT_EQ(squire->getAttachedCards().size(), 1);
    EXPECT_EQ(squire->getAttachedCards().first()->getTokenScript(), QStringLiteral("tok_shield"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(squire->getAttachedCards().isEmpty());
}

TEST_F(TokenAttachedTest, AnIllegalHostLeavesTheTokenUnattachedForTheStateBasedAction)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(castAt(players[0], "Test Land Role", bear), Response::RespOk); // Enchant:Land on a creature
    ASSERT_EQ(roles(players[0]).size(), 1);
    Server_Card *role = roles(players[0]).first();
    EXPECT_EQ(role->getParentCard(), nullptr);
    EXPECT_TRUE(bear->getAttachedCards().isEmpty());
    const QList<SbaFinding> found = sbasOfKind(SbaFinding::UnattachedAura);
    ASSERT_EQ(found.size(), 1);
    EXPECT_EQ(found.first().cardIds, QList<int>{role->getId()});
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(roles(players[0]).isEmpty());
}

TEST_F(TokenAttachedTest, ARoleAttachesToTheCardAnEarlierLinkRemembered)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(castAt(players[0], "Test Remember Role", nullptr), Response::RespOk);
    ASSERT_EQ(roles(players[0]).size(), 1);
    EXPECT_EQ(roles(players[0]).first()->getParentCard(), bear);
    EXPECT_EQ(bear->getAttachedCards(), QList<Server_Card *>{roles(players[0]).first()});

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(roles(players[0]).isEmpty());
    EXPECT_TRUE(bear->getAttachedCards().isEmpty());
}

TEST_F(TokenAttachedTest, ARoleAttachesToTheOnlyPermanentAValidHostNames)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(castAt(players[0], "Test Valid Role", nullptr), Response::RespOk);
    ASSERT_EQ(roles(players[0]).size(), 1);
    EXPECT_EQ(roles(players[0]).first()->getParentCard(), bear);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(roles(players[0]).isEmpty());
    EXPECT_TRUE(bear->getAttachedCards().isEmpty());
}

// LIVING WEAPON (CR 702.92): the Equipment enters, makes the Germ and goes onto it in one resolve. The Germ is 0/0,
// so an attach that failed (or came a resolve later) would leave it dead to the state-based action.
TEST_F(TokenAttachedTest, LivingWeaponPutsTheEquipmentOntoTheGermItMakes)
{
    startGame();
    Server_Card *equipment = enter(players[0], "Test Living Weapon");
    ASSERT_NE(equipment, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr) << "K:Living Weapon is an enters trigger";
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    ASSERT_EQ(germs(players[0]).size(), 1);
    Server_Card *germ = germs(players[0]).first();
    EXPECT_EQ(equipment->getParentCard(), germ) << "the Equipment goes onto the Germ, not the other way round";
    EXPECT_EQ(germ->getAttachedCards(), QList<Server_Card *>{equipment});
    EXPECT_TRUE(sbasOfKind(SbaFinding::ZeroToughness).isEmpty()) << "the Equipment's +1/+1 keeps the 0/0 Germ alive";

    // The cleanup step leaves the pair alone.
    game->markCommandStart();
    game->endTurnToCleanup();
    EXPECT_EQ(equipment->getParentCard(), germ);
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::TABLE)->getCards().contains(germ));
}

TEST_F(TokenAttachedTest, LivingWeaponStaysAttachedWhenTheEquipmentChangesController)
{
    // A later control change moves the Equipment but not the Germ it is attached to: the pair stays attached.
    startGame();
    Server_Card *equipment = enter(players[0], "Test Living Weapon");
    ASSERT_NE(equipment, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    ASSERT_EQ(germs(players[0]).size(), 1);
    Server_Card *germ = germs(players[0]).first();

    ASSERT_EQ(castAt(players[1], "Test Steal", equipment), Response::RespOk);
    EXPECT_EQ(equipment->getZone()->getPlayer(), players[1]) << "the Equipment changed controller";
    EXPECT_EQ(equipment->getParentCard(), germ);
    EXPECT_TRUE(germ->getAttachedCards().contains(equipment));
}

TEST_F(TokenAttachedTest, UndoOfLivingWeaponRemovesTheGermAndDetaches)
{
    startGame();
    Server_Card *equipment = enter(players[0], "Test Living Weapon");
    ASSERT_NE(equipment, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    ASSERT_EQ(germs(players[0]).size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(germs(players[0]).isEmpty());
    EXPECT_EQ(equipment->getParentCard(), nullptr);
}

TEST_F(TokenAttachedTest, WhenTheHostLeavesTheRoleIsLeftForTheStateBasedAction)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(castAt(players[0], "Test Wicked Spell", bear), Response::RespOk);
    ASSERT_TRUE(sbasOfKind(SbaFinding::UnattachedAura).isEmpty());
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, table, {&move}, players[0]->getZones().value(ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    EXPECT_EQ(roles(players[0]).size(), 1);
    EXPECT_EQ(sbasOfKind(SbaFinding::UnattachedAura).size(), 1);
}

} // namespace
