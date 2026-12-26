/** @file attach_move_aura_test.cpp
 *  @brief The activated `AB$ Attach ... Object$ Targeted | Choices$ Creature | Move$ True` (Crown of the Ages,
 *         Kitsune Mystic): the targeted Aura goes to the creature the caster picks, the host it is on is not offered,
 *         a creature the Aura can't enchant is not offered, and undo puts it back. Also the support check of every
 *         card that uses `AttachedTo` in an Attach line. Real-card script text.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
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

// Grouped test: the `rng` the server_remote library references is defined once by movecard_rng.cpp.
extern RNG_Abstract *rng;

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

// The Attach line of each card is Forge syntax; the rest of a card is trimmed to what the check reads.
const char *kScripts[][2] = {
    {"crown", "Name:Test Artifact Alpha\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ Attach | Cost$ 4 T | ValidTgts$ Aura.AttachedTo Creature | TgtPrompt$ Select target Aura attached "
              "to a creature | Object$ Targeted | Choices$ Creature | Move$ True | StackDescription$ "
              "SpellDescription | SpellDescription$ Attach target Aura attached to a creature to another creature.\n"},
    {"mystic", "Name:Test Creature Bravo\nManaCost:3 W\nTypes:Creature Fox Monk\nPT:2/3\n"
               "A:AB$ Attach | Cost$ 1 | ValidTgts$ Aura.AttachedTo Creature | TgtPrompt$ Select target Aura attached "
               "to a creature | Object$ Targeted | Choices$ Creature | Move$ True | StackDescription$ "
               "SpellDescription | SpellDescription$ Attach target Aura attached to a creature to another "
               "creature.\n"},
    {"alteration",
     "Name:Test Instant Charlie\nManaCost:3 U\nTypes:Instant\n"
     "A:SP$ Attach | ValidTgts$ Aura.AttachedTo Creature,Aura.AttachedTo Land | TgtPrompt$ Select target Aura "
     "attached to a creature or land | Object$ Targeted | Choices$ Creature.sharesCardTypeWith AttachedBy "
     "Targeted.Creature,Land.sharesCardTypeWith AttachedBy Targeted.Land | Move$ True | AILogic$ MoveTgtAura | "
     "StackDescription$ SpellDescription | SpellDescription$ Attach target Aura attached to a creature or land to "
     "another permanent of that type.\n"},
    {"fumble",
     "Name:Test Sorcery Delta\nManaCost:3 U\nTypes:Sorcery\n"
     "A:SP$ Charm | Choices$ GainControl\n"
     "SVar:GainControl:DB$ GainControl | Defined$ AttachedTo Targeted.Aura,Equipment | NewController$ You | "
     "SubAbility$ "
     "DBAttach | StackDescription$ None\n"
     "SVar:DBAttach:DB$ Attach | Object$ AttachedTo Targeted.Aura,Equipment | Choices$ Creature | StackDescription$ "
     "None\n"},
    {"spinners",
     "Name:Test Creature Echo\nManaCost:4 U\nTypes:Creature Faerie Wizard\nPT:3/3\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigAuraAttach | "
     "TriggerDescription$ When CARDNAME enters, attach all Auras enchanting target permanent to another permanent "
     "with the same controller.\n"
     "SVar:TrigAuraAttach:DB$ Attach | ValidTgts$ Permanent | TgtPrompt$ Select target permanent to remove auras | "
     "Object$ Valid Aura.AttachedTo Targeted | Choices$ Permanent.sharesControllerWith Targeted | Move$ True | "
     "AILogic$ Unenchanted\n"},
    {"guildmage",
     "Name:Test Creature Foxtrot\nManaCost:G U\nTypes:Creature Elf Wizard\nPT:2/2\n"
     "A:AB$ Attach | Cost$ 1 U | ValidTgts$ Aura.AttachedTo Permanent | TgtPrompt$ Select target aura to move | "
     "Object$ Targeted | Choices$ Permanent.sharesControllerWith AttachedBy Targeted | Move$ True | StackDescription$ "
     "SpellDescription | SpellDescription$ Attach target Aura attached to a permanent to another permanent with the "
     "same controller.\n"},
    {"graft",
     "Name:Test Instant Golf\nManaCost:1 U\nTypes:Instant\n"
     "A:SP$ GainControl | ValidTgts$ Aura.AttachedTo Permanent | TgtPrompt$ Select target Aura attached to a "
     "permanent | SubAbility$ ReEnchant | StackDescription$ SpellDescription | SpellDescription$ Gain control of "
     "target Aura that's attached to a permanent. Attach it to another permanent it can enchant.\n"
     "SVar:ReEnchant:DB$ Attach | Object$ ParentTarget | Move$ True | Choices$ Permanent | StackDescription$ None\n"},
    {"holy", "Name:Test Aura Hotel\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
             "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddPower$ 1 | AddToughness$ 2 | "
             "Description$ Enchanted creature gets +1/+2.\n"},
    {"mine", "Name:Test Own Aura\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature.YouCtrl\n"},
    {"wildgrowth", "Name:Test Aura India\nManaCost:G\nTypes:Enchantment Aura\nK:Enchant:Land\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bears", "Name:Test Creature Juliet\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Artifact Alpha", "Test Instant Charlie", "Test Aura Hotel", "Test Own Aura",
                             "Test Aura India", "Forest"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Creature Juliet", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AttachMoveAuraTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 2; ++i) {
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
                          .maxPlayers = 2,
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
        for (int i = 0; i < 2; ++i) {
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

    void attachTo(Server_Card *aura, Server_Card *host)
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
        ASSERT_EQ(aura->getParentCard(), host);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *from, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Activates ability @p index of @p card and returns the token it put on the stack.
    Server_Card *activate(Server_Card *card, int index)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        const QList<Server_Card *> stack = players[0]->getZones().value(ZoneNames::STACK)->getCards();
        return stack.isEmpty() ? nullptr : stack.last();
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static ServerInfo_Prompt promptOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                return event.GetExtension(Event_PromptRequest::ext).prompt();
            }
        }
        return {};
    }

    static int optionFor(const ServerInfo_Prompt &prompt, const Server_Card *card)
    {
        for (int i = 0; i < prompt.options_size(); ++i) {
            if (prompt.options(i).card_id() == card->getId() &&
                prompt.options(i).player_id() == card->getZone()->getPlayer()->getPlayerId()) {
                return i;
            }
        }
        return -1;
    }

    /// Activates Crown of the Ages at @p aura and resolves it up to the question (or the end).
    Response::ResponseCode crownAt(Server_Card *aura, GameEventStorage &ges, Server_Card *&token)
    {
        Server_Card *crown = put(players[0], "Test Artifact Alpha", ZoneNames::TABLE);
        token = activate(crown, 0);
        if (!token) {
            return Response::RespInternalError;
        }
        EXPECT_EQ(arrow(players[0], token, aura), Response::RespOk);
        return resolve(players[0], token, ges);
    }
};

TEST_F(AttachMoveAuraTest, TheTargetedAuraGoesToTheChosenCreatureNotOfferedItsHost)
{
    startGame();
    Server_Card *hostA = put(players[0], "Test Creature Juliet", ZoneNames::TABLE);
    Server_Card *hostB = put(players[0], "Test Creature Juliet", ZoneNames::TABLE);
    Server_Card *enemy = put(players[1], "Test Creature Juliet", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Aura Hotel", ZoneNames::TABLE);
    attachTo(aura, hostA);

    GameEventStorage ges;
    Server_Card *token = nullptr;
    ASSERT_EQ(crownAt(aura, ges, token), Response::RespOk);
    const ServerInfo_Prompt ask = promptOf(ges);
    ASSERT_EQ(ask.kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(ask.options_size(), 2);
    EXPECT_EQ(optionFor(ask, hostA), -1); // the host it is on is not offered
    ASSERT_GE(optionFor(ask, hostB), 0);
    ASSERT_GE(optionFor(ask, enemy), 0);     // any creature, an opponent's too
    EXPECT_EQ(aura->getParentCard(), hostA); // nothing moves before the answer

    GameEventStorage picked;
    ASSERT_EQ(answer(players[0], ask.prompt_id(), {static_cast<unsigned>(optionFor(ask, enemy))}, picked),
              Response::RespOk);
    EXPECT_EQ(aura->getParentCard(), enemy);
    EXPECT_EQ(aura->getZone()->getPlayer(), players[0]); // the Aura stays under its controller
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(aura->getParentCard(), hostA);
}

TEST_F(AttachMoveAuraTest, ACreatureTheAuraCannotEnchantIsNotOffered)
{
    startGame();
    Server_Card *hostA = put(players[0], "Test Creature Juliet", ZoneNames::TABLE);
    Server_Card *hostB = put(players[0], "Test Creature Juliet", ZoneNames::TABLE);
    Server_Card *enemy = put(players[1], "Test Creature Juliet", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Own Aura", ZoneNames::TABLE); // Enchant creature you control
    attachTo(aura, hostA);

    GameEventStorage ges;
    Server_Card *token = nullptr;
    // The one legal host left is hostB: it is taken without a question.
    ASSERT_EQ(crownAt(aura, ges, token), Response::RespOk);
    EXPECT_EQ(promptOf(ges).options_size(), 0);
    EXPECT_EQ(aura->getParentCard(), hostB);
    EXPECT_NE(aura->getParentCard(), enemy);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(aura->getParentCard(), hostA);
}

TEST_F(AttachMoveAuraTest, WithNoOtherLegalCreatureTheAuraStaysAndNothingIsAttached)
{
    startGame();
    Server_Card *hostA = put(players[0], "Test Creature Juliet", ZoneNames::TABLE);
    Server_Card *enemy = put(players[1], "Test Creature Juliet", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Own Aura", ZoneNames::TABLE);
    attachTo(aura, hostA);

    GameEventStorage ges;
    Server_Card *token = nullptr;
    (void)crownAt(aura, ges, token); // the ability does nothing: no legal creature to move it to
    EXPECT_EQ(promptOf(ges).options_size(), 0);
    EXPECT_EQ(aura->getParentCard(), hostA);
    EXPECT_NE(aura->getParentCard(), enemy);
}

TEST_F(AttachMoveAuraTest, AnAuraOnANonCreatureIsNotALegalTarget)
{
    startGame();
    Server_Card *forest = put(players[0], "Forest", ZoneNames::TABLE);
    Server_Card *bears = put(players[0], "Test Creature Juliet", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Aura India", ZoneNames::TABLE);
    attachTo(aura, forest);

    GameEventStorage ges;
    Server_Card *token = nullptr;
    EXPECT_NE(crownAt(aura, ges, token), Response::RespOk); // target Aura.AttachedTo Creature: a land host fails it
    EXPECT_EQ(aura->getParentCard(), forest);
    EXPECT_EQ(bears->getParentCard(), nullptr);
}

TEST_F(AttachMoveAuraTest, AnUnattachedAuraIsNotALegalTarget)
{
    startGame();
    put(players[0], "Test Creature Juliet", ZoneNames::TABLE);
    put(players[0], "Test Creature Juliet", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Aura Hotel", ZoneNames::TABLE);
    GameEventStorage ges;
    Server_Card *token = nullptr;
    EXPECT_NE(crownAt(aura, ges, token), Response::RespOk);
    EXPECT_EQ(aura->getParentCard(), nullptr);
}

TEST_F(AttachMoveAuraTest, EnchantmentAlterationOffersOnlyOtherCreaturesForAnAuraOnACreature)
{
    startGame();
    Server_Card *hostA = put(players[0], "Test Creature Juliet", ZoneNames::TABLE);
    Server_Card *hostB = put(players[0], "Test Creature Juliet", ZoneNames::TABLE);
    Server_Card *enemy = put(players[1], "Test Creature Juliet", ZoneNames::TABLE);
    Server_Card *forest = put(players[0], "Forest", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Aura Hotel", ZoneNames::TABLE);
    attachTo(aura, hostA);

    Server_Card *spell = put(players[0], "Test Instant Charlie", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, aura), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const ServerInfo_Prompt ask = promptOf(ges);
    ASSERT_EQ(ask.kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(ask.options_size(), 2);
    EXPECT_EQ(optionFor(ask, hostA), -1);  // the host it is on is not offered
    EXPECT_EQ(optionFor(ask, forest), -1); // a land is not the type of a creature host
    ASSERT_GE(optionFor(ask, hostB), 0);
    ASSERT_GE(optionFor(ask, enemy), 0);
    EXPECT_EQ(aura->getParentCard(), hostA);

    GameEventStorage picked;
    ASSERT_EQ(answer(players[0], ask.prompt_id(), {static_cast<unsigned>(optionFor(ask, enemy))}, picked),
              Response::RespOk);
    EXPECT_EQ(aura->getParentCard(), enemy);
}

TEST_F(AttachMoveAuraTest, SupportCheckOfEveryCardWithAnAttachedToAttachLine)
{
    const auto supported = [&](const QString &name) {
        const auto lookup = server.library.find(name);
        EXPECT_TRUE(lookup) << name.toStdString();
        if (!lookup) {
            return false;
        }
        for (const rules::AbilitySupport &ability : rules::checkSupport(lookup.script->faces[lookup.face]).abilities) {
            if (!ability.supported) {
                return false;
            }
        }
        return true;
    };
    EXPECT_TRUE(supported("Test Artifact Alpha"));
    EXPECT_TRUE(supported("Test Creature Bravo"));
    // "Another permanent of the type of the Aura's host" is read by the Attach handler.
    EXPECT_TRUE(supported("Test Instant Charlie"));
    // The server doesn't judge this clause (several Auras): manual.
    EXPECT_FALSE(supported("Test Sorcery Delta"));
    // Every Aura on the target moves to another permanent with the target's controller (Glamer Spinners).
    EXPECT_TRUE(supported("Test Creature Echo"));
    // "Same controller as the permanent the Aura is attached to" is read by the Attach handler.
    EXPECT_TRUE(supported("Test Creature Foxtrot"));
    // GainControl takes the Aura first and the attach follows it to the new controller's battlefield (Aura Graft).
    EXPECT_TRUE(supported("Test Instant Golf"));
}

} // namespace
