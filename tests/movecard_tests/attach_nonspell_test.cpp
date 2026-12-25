/** @file attach_nonspell_test.cpp
 *  @brief Tests for `DB$ Attach` steps (ATTACH-NONSPELL): an enters trigger that attaches its source to a target,
 *         a trigger that attaches to the card that triggered it, attach-all onto the source, an Aura moved by a
 *         spell's second target, refusals, undo, and manual play with automation off. Real-card scripts.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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

// `RNG_Abstract *rng` is defined by the linked server library; tests only assign it.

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
    {"mithril",
     "Name:Test Equipment Alpha\nManaCost:3\nTypes:Legendary Artifact Equipment\nK:Flash\nK:Indestructible\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigAttach | "
     "TriggerDescription$ When CARDNAME enters, attach it to target legendary creature you control.\n"
     "SVar:TrigAttach:DB$ Attach | ValidTgts$ Creature.YouCtrl+Legendary | TgtPrompt$ Select target legendary "
     "creature you control.\n"
     "S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddKeyword$ Indestructible | "
     "Description$ Equipped creature has indestructible.\nK:Equip:3\n"},
    {"cloak",
     "Name:Test Equipment Bravo\nManaCost:2\nTypes:Kindred Artifact Rogue Equipment\nK:Equip:3\n"
     "S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddPower$ 2 | AddKeyword$ Shroud | "
     "Description$ Equipped creature gets +2/+0 and has shroud.\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.Rogue | TriggerZones$ "
     "Battlefield | Execute$ TrigAttach | OptionalDecider$ You | TriggerDescription$ Whenever a Rogue creature "
     "enters, you may attach CARDNAME to it.\n"
     "SVar:TrigAttach:DB$ Attach | Defined$ TriggeredCardLKICopy\n"},
    {"battlemaster",
     "Name:Test Creature Charlie\nManaCost:4 R\nTypes:Creature Human Warrior\nPT:2/2\nK:Haste\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ "
     "TrigAttachAll | TriggerDescription$ When CARDNAME enters, attach all Equipment on the battlefield "
     "to it.\n"
     "SVar:TrigAttachAll:DB$ Attach | Object$ Valid Equipment | Defined$ Self\n"},
    {"finesse", "Name:Test Instant Delta\nManaCost:U\nTypes:Instant\n"
                "A:SP$ TargetOnly | ValidTgts$ Aura.YouCtrl | TgtPrompt$ Select target aura you control | SubAbility$ "
                "FinesseAttach | StackDescription$ None | SpellDescription$ Attach target Aura you control to target "
                "creature. Draw a card.\n"
                "SVar:FinesseAttach:DB$ Attach | Object$ ParentTarget | ValidTgts$ Creature | SubAbility$ DBDraw\n"
                "SVar:DBDraw:DB$ Draw\n"},
    {"holy", "Name:Test Aura Echo\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
             "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddPower$ 1 | AddToughness$ 2 | "
             "Description$ Enchanted creature gets +1/+2.\n"},
    {"bonesplitter", "Name:Test Equipment Foxtrot\nManaCost:1\nTypes:Artifact Equipment\nK:Equip:1\n"
                     "S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddPower$ 2 | Description$ "
                     "Equipped creature gets +2/+0.\n"},
    {"isamaru", "Name:Test Creature Golf\nManaCost:W\nTypes:Legendary Creature Dog\nPT:2/2\n"},
    {"cutthroat", "Name:Test Creature Hotel\nManaCost:3 U\nTypes:Creature Salamander Rogue\nPT:2/4\n"},
    {"wildgrowth", "Name:Test Aura India\nManaCost:G\nTypes:Enchantment Aura\nK:Enchant:Land\n"
                   "T:Mode$ TapsForMana | ValidCard$ Card.AttachedBy | Execute$ TrigMana | TriggerZones$ Battlefield | "
                   "Static$ True | TriggerDescription$ Whenever enchanted land is tapped for mana, its controller adds "
                   "an additional {G}.\n"
                   "SVar:TrigMana:DB$ ManaReflected | ColorOrType$ Type | Produced$ G | Defined$ TriggeredActivator\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"consecrate",
     "Name:Test Aura Juliet\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Land\n"
     "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Land | AddKeyword$ Indestructible | "
     "Description$ Enchanted land has indestructible.\n"
     "S:Mode$ CantAttach | ValidCard$ Aura.Other | Target$ Land.EnchantedBy | Description$ Enchanted land "
     "can't be enchanted by other Auras.\n"
     "SVar:NonStackingAttachEffect:True\n"},
    // The older Forge Aura shape (an `SP$ Attach` line), which the server attaches on resolve; a K:Enchant-only Aura
    // spell enters unattached and is attached by hand.
    {"landaura", "Name:Test Land Aura\nManaCost:G\nTypes:Enchantment Aura\nK:Enchant:Land\n"
                 "A:SP$ Attach | Cost$ G | ValidTgts$ Land | AILogic$ Pump\n"},
    // ATTACH-PARAMS: "up to one target" (TargetMin$ 0) and an Equipment targeted onto the source (Object$ Targeted).
    {"optcoat",
     "Name:Optional Coat\nManaCost:3\nTypes:Artifact Equipment\nK:Equip:3\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigAttach | "
     "TriggerDescription$ When CARDNAME enters, attach it to up to one target creature you control.\n"
     "SVar:TrigAttach:DB$ Attach | ValidTgts$ Creature.YouCtrl | TargetMin$ 0 | TargetMax$ 1 | TgtPrompt$ Select up to "
     "one target creature you control\n"},
    {"armorer",
     "Name:Roving Armorer\nManaCost:3\nTypes:Creature Human Artificer\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigAttach | "
     "TriggerDescription$ When CARDNAME enters, attach up to one target Equipment you control to it.\n"
     "SVar:TrigAttach:DB$ Attach | ValidTgts$ Equipment.YouCtrl | TargetMin$ 0 | TargetMax$ 1 | TgtPrompt$ Select up "
     "to one target Equipment you control | Object$ Targeted | Defined$ Self\n"},
    // ATTACH-CHOICES: the caster picks the host (Object$ Self) or the Equipment (only Defined$) from `Choices$`.
    {"giftcoat",
     "Name:Gift Coat\nManaCost:3\nTypes:Artifact Equipment\nK:Equip:3\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigAttach | "
     "TriggerDescription$ When CARDNAME enters, you may attach it to a creature you control.\n"
     "SVar:TrigAttach:DB$ Attach | Choices$ Creature.YouCtrl | ChoiceTitle$ Choose a creature | Object$ Self | "
     "Optional$ True\n"},
    {"forcedcoat",
     "Name:Forced Coat\nManaCost:3\nTypes:Artifact Equipment\nK:Equip:3\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigAttach | "
     "TriggerDescription$ When CARDNAME enters, attach it to a creature you control.\n"
     "SVar:TrigAttach:DB$ Attach | Choices$ Creature.YouCtrl | Object$ Self\n"},
    {"heir",
     "Name:Equipment Heir\nManaCost:3\nTypes:Creature Human Artificer\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigAttach | "
     "TriggerDescription$ When CARDNAME enters, you may attach an Equipment you control to it.\n"
     "SVar:TrigAttach:DB$ Attach | Optional$ True | Choices$ Equipment.YouCtrl | ChoiceTitle$ Choose an Equipment | "
     "Defined$ Self | Move$ True\n"},
    {"bears", "Name:Test Creature Kilo\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // A CantAttach static the server can't read: it may or may not stop an Equipment.
    {"fussy", "Name:Fussy Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
              "S:Mode$ CantAttach | ValidCard$ Card.Equipment+unreadableProp | Target$ Card.Self | Description$ "
              "CARDNAME can't be equipped by some Equipment.\n"},
    {"brawler", "Name:Test Creature Lima\nManaCost:2 R\nTypes:Creature Goblin Warrior\nPT:2/2\nK:First Strike\n"
                "S:Mode$ CantAttach | ValidCard$ Card.Equipment | Target$ Card.Self | Description$ CARDNAME can't be "
                "equipped.\n"},
    // ATTACH-PLAYER: a `DB$ Attach` that puts a Curse on the player its trigger targeted.
    {"hex", "Name:Test Hex\nManaCost:1 B\nTypes:Enchantment Aura Curse\nK:Enchant:Player\n"},
    {"cursekeeper",
     "Name:Curse Keeper\nManaCost:2 B\nTypes:Creature Human Wizard\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigAttach | "
     "TriggerDescription$ When CARDNAME enters, attach a Curse you control to target player.\n"
     "SVar:TrigAttach:DB$ Attach | ValidTgts$ Player | TgtPrompt$ Select target player | Object$ Valid Aura.YouCtrl | "
     "Defined$ Targeted\n"},
    // ATTACH-PLAYER: `PlayerChoices$` picks the host player.
    {"cursemover",
     "Name:Curse Mover\nManaCost:2 B\nTypes:Creature Human Wizard\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigAttach | "
     "TriggerDescription$ When CARDNAME enters, move a Curse you control to an opponent of your choice.\n"
     "SVar:TrigAttach:DB$ Attach | Object$ Valid Aura.YouCtrl | PlayerChoices$ Opponent | ChoiceTitle$ Choose an "
     "opponent\n"},
    // ATTACH-CHOOSER: an opponent's creature triggers the Attach, and that player (the triggering card's
    // controller) picks the host instead of the Aura's controller.
    {"chooseraura", "Name:Chooser Aura\nManaCost:G\nTypes:Enchantment Aura\nK:Enchant:Land\n"
                    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.OppCtrl | "
                    "TriggerZones$ Battlefield | Execute$ TrigAttach | TriggerDescription$ Whenever an opponent's "
                    "creature enters, attach CARDNAME to a land of that player's choice.\n"
                    "SVar:TrigAttach:DB$ Attach | Choices$ Land | Object$ Self | Chooser$ TriggeredCardController\n"},
    // ATTACH-NONCREATURE: a `DB$ Attach` that puts an Aura on a targeted non-creature permanent.
    {"landbinder",
     "Name:Land Binder\nManaCost:2 G\nTypes:Creature Human Druid\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigAttach | "
     "TriggerDescription$ When CARDNAME enters, attach an Aura you control to target land.\n"
     "SVar:TrigAttach:DB$ Attach | ValidTgts$ Land | Object$ Valid Aura.YouCtrl | Defined$ Targeted\n"},
    // ATTACH-PLAYER: an Equipment can't be attached to a player.
    {"swordbearer",
     "Name:Sword Bearer\nManaCost:2 W\nTypes:Creature Human Soldier\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigAttach | "
     "TriggerDescription$ When CARDNAME enters, attach an Equipment you control to target opponent.\n"
     "SVar:TrigAttach:DB$ Attach | ValidTgts$ Player | Object$ Valid Equipment.YouCtrl | Defined$ Targeted\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Equipment Alpha",
                             "Test Equipment Bravo",
                             "Test Creature Charlie",
                             "Test Instant Delta",
                             "Test Aura Echo",
                             "Test Equipment Foxtrot",
                             "Test Creature Golf",
                             "Test Creature Hotel",
                             "Test Aura India",
                             "Forest",
                             "Test Creature Lima",
                             "Test Aura Juliet",
                             "Test Land Aura",
                             "Optional Coat",
                             "Roving Armorer",
                             "Gift Coat",
                             "Forced Coat",
                             "Equipment Heir",
                             "Fussy Bear",
                             "Test Hex",
                             "Curse Keeper",
                             "Curse Mover",
                             "Land Binder",
                             "Sword Bearer",
                             "Chooser Aura"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Creature Kilo", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AttachNonSpellTest : public ::testing::Test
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

    static Response::ResponseCode arrowToPlayer(Server_Player *player, const Server_Card *spell, Server_Player *target)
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

    /// Casts @p spell at @p target: puts it on the stack with an arrow and resolves it.
    Response::ResponseCode castAt(Server_Player *caster, const QString &spell, Server_Card *target)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        (void)arrow(caster, onStack, target); // an arrow to a face-down card is refused: the resolve then has no target
        return resolve(caster, onStack);
    }

    /// Enters a card from hand onto the battlefield by a move, as a client would, and returns it. @p promptOut gets
    /// the question the move asked (an Aura entering without being cast asks what it enchants).
    Server_Card *enter(Server_Player *player, const QString &name, ServerInfo_Prompt *promptOut = nullptr)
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
        if (promptOut) {
            *promptOut = promptOf(ges);
        }
        return player->getZones().value(ZoneNames::TABLE)->getCard(card->getId());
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

    /// The prompt the resolve stopped to ask the responder, or an empty one.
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

    /// The index of the option that names card @p id in @p prompt, or -1.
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

    /// The index of the option that names player @p player (not a card) in @p prompt, or -1.
    static int optionForPlayer(const ServerInfo_Prompt &prompt, const Server_Player *player)
    {
        for (int i = 0; i < prompt.options_size(); ++i) {
            if (prompt.options(i).player_id() == player->getPlayerId() && prompt.options(i).card_id() == -1) {
                return i;
            }
        }
        return -1;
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

TEST_F(AttachNonSpellTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    for (const char *line :
         {"DB$ Attach | ValidTgts$ Creature.YouCtrl+Legendary", "DB$ Attach | Defined$ TriggeredCardLKICopy",
          "DB$ Attach | Object$ Valid Equipment | Defined$ Self",
          "DB$ Attach | Object$ ParentTarget | ValidTgts$ Creature", "DB$ Attach | Defined$ Remembered",
          "DB$ Attach | Object$ ParentTarget | Defined$ Self",
          "DB$ Attach | ValidTgts$ Creature.YouCtrl | TargetMin$ 0 | TargetMax$ 1",
          "DB$ Attach | ValidTgts$ Equipment.YouCtrl | TargetMin$ 0 | TargetMax$ 1 | Object$ Targeted | Defined$ Self",
          "DB$ Attach | ValidTgts$ Equipment | Object$ ThisTargetedCard | Defined$ Self",
          "DB$ Attach | Choices$ Creature.YouCtrl | ChoiceTitle$ Pick | Object$ Self | Optional$ True",
          "DB$ Attach | Choices$ Equipment.YouCtrl | Defined$ Self | Optional$ True | Move$ True",
          "DB$ Attach | Object$ Remembered | Choices$ Creature.YouCtrl | Chooser$ You",
          // A `Valid <selector>` host is read like any other card set (the handler refuses when it names several).
          "DB$ Attach | Defined$ Valid Creature",
          "AB$ Attach | Cost$ 1 | ValidTgts$ Aura.AttachedTo Creature | Object$ Targeted | Choices$ Creature | "
          "Move$ True",
          // ATTACH-PLAYER: a Curse's player host, named or picked.
          "DB$ Attach | Defined$ Opponent", "DB$ Attach | Defined$ Player", "DB$ Attach | Defined$ Targeted",
          "DB$ Attach | ValidTgts$ Player | Object$ Valid Aura.YouCtrl | Defined$ Targeted",
          "DB$ Attach | Object$ Valid Aura.YouCtrl | PlayerChoices$ Opponent | ChoiceTitle$ Choose an opponent",
          // #2956: another player may pick the host.
          "DB$ Attach | Choices$ Creature | Chooser$ Opponent"}) {
        EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(line)), QStringList{}) << line;
    }
    // Players, a chosen host, an Aura moved by an earlier link's target (Aura Graft's GainControl takes it first),
    // several hosts and a host the ability both targets and names stay manual. The activated "move target Aura attached
    // to a creature" shape with `Choices$ Creature` is automated (attach_move_aura_test).
    for (const char *line :
         {"DB$ Attach | ValidTgts$ Player", "DB$ Attach | Choices$ Opponent",
          "DB$ Attach | Choices$ Creature | Chooser$ Opponents",
          "DB$ Attach | Choices$ Creature.sharesControllerWith Targeted",
          "DB$ Attach | Choices$ Creature | Object$ Self | Defined$ Targeted",
          "DB$ Attach | Chooser$ You | Defined$ Self",
          "DB$ Attach | Choices$ Creature.YouCtrl | RememberAttached$ Maybe",
          "DB$ Attach | ValidTgts$ Creature | Move$ True | Choices$ Creature | Chooser$ Defined",
          "DB$ Attach | Choices$ Creature | PlayerChoices$ Player",
          "DB$ Attach | Object$ ParentTarget | Move$ True | Choices$ Permanent",
          "DB$ Attach | Defined$ Self & Remembered", "DB$ Attach | ValidTgts$ Creature | Defined$ Self",
          // #2145 made a lone `Defined$ Valid <sel>` host supported (asserted below); combined with another host it
          // is still more than one host.
          "DB$ Attach | Defined$ Valid Creature & Self", "DB$ Attach",
          "DB$ Attach | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ MaxTargets",
          "DB$ Attach | ValidTgts$ Creature | TargetMax$ 2",
          "DB$ Attach | ValidTgts$ Equipment | Object$ Targeted | Defined$ Targeted",
          "DB$ Attach | ValidTgts$ Equipment | Object$ Targeted",
          // ATTACH-PLAYER: a player target without a host form to read it, and two choice forms.
          "DB$ Attach | ValidTgts$ Player", "DB$ Attach | Choices$ Creature | PlayerChoices$ Opponent"}) {
        EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(line)).isEmpty()) << line;
    }
    // #2145: a `Valid <sel>` host is read; the handler refuses at resolve when it names more than one permanent.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Attach | Defined$ Valid Creature")), QStringList{});
    // A face whose only gap was the step is now fully automated.
    const auto lookup = server.library.find(QStringLiteral("Test Creature Charlie"));
    ASSERT_TRUE(lookup);
    for (const rules::AbilitySupport &ability : rules::checkSupport(lookup.script->faces[lookup.face]).abilities) {
        EXPECT_TRUE(ability.supported) << ability.reasons.join(',').toStdString();
    }
}

TEST_F(AttachNonSpellTest, MithrilCoatAttachesToItsTargetAndUndoDetaches)
{
    startGame();
    Server_Card *isamaru = put(players[0], "Test Creature Golf", ZoneNames::TABLE);
    Server_Card *coat = enter(players[0], "Test Equipment Alpha");
    ASSERT_NE(coat, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(arrow(players[0], offer, isamaru), Response::RespOk);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(coat->getParentCard(), isamaru);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(coat->getParentCard(), nullptr);
}

TEST_F(AttachNonSpellTest, UpToOneTargetAttachesWhenChosenAndDoesNothingWhenNot)
{
    startGame();
    Server_Card *isamaru = put(players[0], "Test Creature Golf", ZoneNames::TABLE);
    Server_Card *coat = enter(players[0], "Optional Coat");
    ASSERT_NE(coat, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(arrow(players[0], offer, isamaru), Response::RespOk);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(coat->getParentCard(), isamaru);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(coat->getParentCard(), nullptr);

    // No target chosen: "up to one" resolves to nothing, and the coat stays unattached.
    put(players[1], "Test Creature Golf", ZoneNames::TABLE);
    Server_Card *second = enter(players[1], "Optional Coat");
    Server_Card *secondOffer = offerOn(players[1]);
    ASSERT_NE(secondOffer, nullptr);
    ASSERT_EQ(resolve(players[1], secondOffer), Response::RespOk);
    EXPECT_EQ(second->getParentCard(), nullptr);
}

TEST_F(AttachNonSpellTest, ATargetedEquipmentIsAttachedToTheSource)
{
    startGame();
    Server_Card *sword = put(players[0], "Test Equipment Foxtrot", ZoneNames::TABLE);
    Server_Card *armorer = enter(players[0], "Roving Armorer");
    ASSERT_NE(armorer, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(arrow(players[0], offer, sword), Response::RespOk);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(sword->getParentCard(), armorer);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(sword->getParentCard(), nullptr);

    // Nothing targeted: nothing happens.
    Server_Card *otherSword = put(players[1], "Test Equipment Foxtrot", ZoneNames::TABLE);
    Server_Card *second = enter(players[1], "Roving Armorer");
    Server_Card *secondOffer = offerOn(players[1]);
    ASSERT_NE(secondOffer, nullptr);
    ASSERT_EQ(resolve(players[1], secondOffer), Response::RespOk);
    EXPECT_EQ(otherSword->getParentCard(), nullptr);
    EXPECT_NE(second, nullptr);
}

TEST_F(AttachNonSpellTest, MithrilCoatRefusesATargetItsSelectorRules)
{
    startGame();
    Server_Card *bears = put(players[0], "Test Creature Kilo", ZoneNames::TABLE);
    Server_Card *coat = enter(players[0], "Test Equipment Alpha");
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    (void)arrow(players[0], offer, bears); // not legendary
    EXPECT_NE(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(coat->getParentCard(), nullptr);
}

TEST_F(AttachNonSpellTest, ACantAttachStaticThatDoesNotCoverTheAttachLetsItGoAhead)
{
    // CANTATTACH: Goblin Brawler only stops Equipment going on itself; Mithril Coat still goes on Isamaru.
    startGame();
    Server_Card *brawler = put(players[0], "Test Creature Lima", ZoneNames::TABLE);
    Server_Card *isamaru = put(players[0], "Test Creature Golf", ZoneNames::TABLE);
    Server_Card *coat = enter(players[0], "Test Equipment Alpha");
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(arrow(players[0], offer, isamaru), Response::RespOk);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(coat->getParentCard(), isamaru);
    EXPECT_TRUE(brawler->getAttachedCards().isEmpty());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(coat->getParentCard(), nullptr);
}

TEST_F(AttachNonSpellTest, ConsecrateLandStopsAnotherAuraButNotOnADifferentLand)
{
    // CANTATTACH: `ValidCard$ Aura.Other | Target$ Land.EnchantedBy`. an Aura spell can't be attached to the land
    // Consecrate Land enchants (it fizzles); onto another Forest it resolves, and undo puts it back on the stack.
    startGame();
    Server_Card *consecrated = put(players[0], "Forest", ZoneNames::TABLE);
    Server_Card *plain = put(players[0], "Forest", ZoneNames::TABLE);
    Server_Card *consecrate = put(players[0], "Test Aura Juliet", ZoneNames::TABLE);
    Command_AttachCard attach;
    attach.set_start_zone(ZoneNames::TABLE);
    attach.set_card_id(consecrate->getId());
    attach.set_target_player_id(players[0]->getPlayerId());
    attach.set_target_zone(ZoneNames::TABLE);
    attach.set_target_card_id(consecrated->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdAttachCard(attach, rc, ges), Response::RespOk);

    Server_Card *growth = put(players[0], "Test Land Aura", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], growth, consecrated), Response::RespOk);
    ASSERT_EQ(resolve(players[0], growth), Response::RespOk); // 608.3b: the land isn't a legal host, the Aura fizzles
    EXPECT_EQ(growth->getParentCard(), nullptr);
    EXPECT_EQ(consecrated->getAttachedCards().size(), 1);
    EXPECT_EQ(growth->getZone(), players[0]->getZones().value(ZoneNames::GRAVE));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(growth->getZone(), players[0]->getZones().value(ZoneNames::STACK));
    CardToMove away;
    away.set_card_id(growth->getId());
    GameEventStorage moved;
    ASSERT_EQ(players[0]->moveCard(moved, players[0]->getZones().value(ZoneNames::STACK), {&away},
                                   players[0]->getZones().value(ZoneNames::GRAVE), 0, 0),
              Response::RespOk);

    Server_Card *second = put(players[0], "Test Land Aura", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], second, plain), Response::RespOk);
    ASSERT_EQ(resolve(players[0], second), Response::RespOk);
    EXPECT_EQ(second->getParentCard(), plain);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(second->getParentCard(), nullptr);
    EXPECT_EQ(second->getZone(), players[0]->getZones().value(ZoneNames::STACK));
}

TEST_F(AttachNonSpellTest, CloakAndDaggerFollowsTheRogueThatEntered)
{
    startGame();
    Server_Card *cloak = put(players[0], "Test Equipment Bravo", ZoneNames::TABLE);
    Server_Card *rogue = enter(players[0], "Test Creature Hotel");
    ASSERT_NE(rogue, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(cloak->getParentCard(), rogue);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(cloak->getParentCard(), nullptr);
}

TEST_F(AttachNonSpellTest, VulshokBattlemasterTakesEveryEquipmentAndUndoPutsThemBack)
{
    startGame();
    Server_Card *bears = put(players[0], "Test Creature Kilo", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Equipment Foxtrot", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Equipment Foxtrot", ZoneNames::TABLE);
    Command_AttachCard attach;
    attach.set_start_zone(ZoneNames::TABLE);
    attach.set_card_id(mine->getId());
    attach.set_target_player_id(players[0]->getPlayerId());
    attach.set_target_zone(ZoneNames::TABLE);
    attach.set_target_card_id(bears->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdAttachCard(attach, rc, ges), Response::RespOk);
    ASSERT_EQ(mine->getParentCard(), bears);

    Server_Card *master = enter(players[0], "Test Creature Charlie");
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(mine->getParentCard(), master);
    EXPECT_EQ(theirs->getParentCard(), master);
    EXPECT_EQ(theirs->getZone()->getPlayer(), players[1]); // control of the Equipment doesn't change
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(mine->getParentCard(), bears);
    EXPECT_EQ(theirs->getParentCard(), nullptr);
}

TEST_F(AttachNonSpellTest, AuraFinesseMovesTheAuraToTheSecondTarget)
{
    startGame();
    Server_Card *bears = put(players[0], "Test Creature Kilo", ZoneNames::TABLE);
    Server_Card *other = put(players[1], "Test Creature Kilo", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Aura Echo", ZoneNames::TABLE);
    Command_AttachCard attach;
    attach.set_start_zone(ZoneNames::TABLE);
    attach.set_card_id(aura->getId());
    attach.set_target_player_id(players[0]->getPlayerId());
    attach.set_target_zone(ZoneNames::TABLE);
    attach.set_target_card_id(bears->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdAttachCard(attach, rc, ges), Response::RespOk);

    const int handBefore = players[0]->getZones().value(ZoneNames::HAND)->getCards().size();
    Server_Card *spell = put(players[0], "Test Instant Delta", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, aura), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, other), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(aura->getParentCard(), other);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), handBefore + 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(aura->getParentCard(), bears);
}

TEST_F(AttachNonSpellTest, CloakAndDaggerIsRefusedWhenTheRogueIsGone)
{
    startGame();
    Server_Card *cloak = put(players[0], "Test Equipment Bravo", ZoneNames::TABLE);
    Server_Card *rogue = enter(players[0], "Test Creature Hotel");
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    CardToMove move;
    move.set_card_id(rogue->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, table, {&move}, players[0]->getZones().value(ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    EXPECT_NE(resolve(players[0], offer), Response::RespOk); // the triggering card left: refused, attach by hand
    EXPECT_EQ(cloak->getParentCard(), nullptr);
    EXPECT_EQ(cloak->getZone(), table);
}

TEST_F(AttachNonSpellTest, AuraFinesseRefusesAHostTheAurasEnchantRules)
{
    startGame();
    Server_Card *forest = put(players[0], "Forest", ZoneNames::TABLE);
    Server_Card *bears = put(players[0], "Test Creature Kilo", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Aura India", ZoneNames::TABLE);
    Command_AttachCard attach;
    attach.set_start_zone(ZoneNames::TABLE);
    attach.set_card_id(aura->getId());
    attach.set_target_player_id(players[0]->getPlayerId());
    attach.set_target_zone(ZoneNames::TABLE);
    attach.set_target_card_id(forest->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdAttachCard(attach, rc, ges), Response::RespOk);

    const int handBefore = players[0]->getZones().value(ZoneNames::HAND)->getCards().size();
    Server_Card *spell = put(players[0], "Test Instant Delta", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, aura), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, bears), Response::RespOk);
    EXPECT_NE(resolve(players[0], spell), Response::RespOk); // Enchant land: a creature isn't a legal host
    EXPECT_EQ(aura->getParentCard(), forest);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), handBefore); // no draw either
}

TEST_F(AttachNonSpellTest, TheChosenHostGetsTheEquipmentAndUndoDetachesIt)
{
    startGame();
    Server_Card *isamaru = put(players[0], "Test Creature Golf", ZoneNames::TABLE);
    Server_Card *bears = put(players[0], "Test Creature Kilo", ZoneNames::TABLE);
    Server_Card *enemy = put(players[1], "Test Creature Kilo", ZoneNames::TABLE);
    Server_Card *coat = enter(players[0], "Gift Coat");
    ASSERT_NE(coat, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    const ServerInfo_Prompt may = promptOf(ges); // Optional$ True: the resolver's yes/no first
    EXPECT_EQ(may.kind(), ServerInfo_Prompt::CONFIRM);
    GameEventStorage yes;
    ASSERT_EQ(answer(players[0], may.prompt_id(), {0}, yes), Response::RespOk);
    const ServerInfo_Prompt ask = promptOf(yes);
    EXPECT_EQ(ask.kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(ask.options_size(), 2); // your creatures only
    EXPECT_EQ(optionFor(ask, enemy), -1);
    EXPECT_EQ(coat->getParentCard(), nullptr); // nothing changes until answered
    const int pick = optionFor(ask, bears);
    ASSERT_GE(pick, 0);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], ask.prompt_id(), {unsigned(pick)}, done), Response::RespOk);
    EXPECT_EQ(coat->getParentCard(), bears);
    EXPECT_NE(isamaru, nullptr);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(coat->getParentCard(), nullptr);
}

TEST_F(AttachNonSpellTest, AnOptionalChoiceCanBeDeclinedWithNo)
{
    startGame();
    put(players[0], "Test Creature Golf", ZoneNames::TABLE);
    Server_Card *coat = enter(players[0], "Gift Coat");
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    const ServerInfo_Prompt may = promptOf(ges);
    ASSERT_EQ(may.kind(), ServerInfo_Prompt::CONFIRM);
    GameEventStorage no;
    ASSERT_EQ(answer(players[0], may.prompt_id(), {1}, no), Response::RespOk);
    EXPECT_EQ(coat->getParentCard(), nullptr);
    EXPECT_EQ(promptOf(no).options_size(), 0); // no pick follows a "no"
}

TEST_F(AttachNonSpellTest, AMandatoryChoiceWithOneLegalHostIsMadeWithoutAsking)
{
    startGame();
    Server_Card *isamaru = put(players[0], "Test Creature Golf", ZoneNames::TABLE);
    Server_Card *coat = enter(players[0], "Forced Coat");
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    EXPECT_EQ(promptOf(ges).options_size(), 0);
    EXPECT_EQ(coat->getParentCard(), isamaru);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(coat->getParentCard(), nullptr);
}

TEST_F(AttachNonSpellTest, AHostTheServerCantJudgeRefusesInsteadOfTakingTheOtherOne)
{
    startGame();
    put(players[0], "Test Creature Golf", ZoneNames::TABLE);
    put(players[0], "Fussy Bear", ZoneNames::TABLE);
    Server_Card *coat = enter(players[0], "Forced Coat");
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], offer, ges), Response::RespOk); // not auto-taken: attach it by hand
    EXPECT_EQ(coat->getParentCard(), nullptr);
}

TEST_F(AttachNonSpellTest, OnlyHostsTheServerCantJudgeRefuseInsteadOfDoingNothing)
{
    startGame();
    put(players[0], "Fussy Bear", ZoneNames::TABLE);
    Server_Card *coat = enter(players[0], "Forced Coat");
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], offer, ges), Response::RespOk);
    EXPECT_EQ(coat->getParentCard(), nullptr);
}

TEST_F(AttachNonSpellTest, TheChosenEquipmentMovesToTheSourceAndUndoPutsItBack)
{
    startGame();
    Server_Card *isamaru = put(players[0], "Test Creature Golf", ZoneNames::TABLE);
    Server_Card *sword = put(players[0], "Test Equipment Foxtrot", ZoneNames::TABLE);
    Server_Card *mithril = put(players[0], "Test Equipment Alpha", ZoneNames::TABLE);
    put(players[1], "Test Equipment Foxtrot", ZoneNames::TABLE);
    Command_AttachCard attach;
    attach.set_start_zone(ZoneNames::TABLE);
    attach.set_card_id(sword->getId());
    attach.set_target_player_id(players[0]->getPlayerId());
    attach.set_target_zone(ZoneNames::TABLE);
    attach.set_target_card_id(isamaru->getId());
    ResponseContainer rc(0);
    GameEventStorage attachEvents;
    ASSERT_EQ(players[0]->cmdAttachCard(attach, rc, attachEvents), Response::RespOk);

    Server_Card *heir = enter(players[0], "Equipment Heir");
    ASSERT_NE(heir, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    GameEventStorage yes;
    ASSERT_EQ(answer(players[0], promptOf(ges).prompt_id(), {0}, yes), Response::RespOk); // Optional$: yes
    const ServerInfo_Prompt ask = promptOf(yes);
    EXPECT_EQ(ask.options_size(), 2); // your two Equipment, not the opponent's
    const int pick = optionFor(ask, sword);
    ASSERT_GE(pick, 0);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], ask.prompt_id(), {unsigned(pick)}, done), Response::RespOk);
    EXPECT_EQ(sword->getParentCard(), heir); // moved from Isamaru
    EXPECT_EQ(mithril->getParentCard(), nullptr);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(sword->getParentCard(), isamaru);
}

TEST_F(AttachNonSpellTest, ACurseIsAttachedToTheTargetedPlayerAndUndoPutsItBack)
{
    // ATTACH-PLAYER: `DB$ Attach | ValidTgts$ Player | Object$ Valid Aura.YouCtrl | Defined$ Targeted`.
    startGame();
    Server_Card *hex = put(players[0], "Test Hex", ZoneNames::TABLE);
    ASSERT_NE(hex, nullptr);
    Server_Card *keeper = enter(players[0], "Curse Keeper");
    ASSERT_NE(keeper, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(arrowToPlayer(players[0], offer, players[1]), Response::RespOk);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(hex->getEnchantedPlayerId(), players[1]->getPlayerId());
    EXPECT_EQ(hex->getParentCard(), nullptr); // on a player, not a permanent

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(hex->getEnchantedPlayerId(), -1);
}

TEST_F(AttachNonSpellTest, PlayerChoicesAsksWhichOpponentAndMovesTheCurse)
{
    // ATTACH-PLAYER: the Curse starts on player A and `PlayerChoices$ Opponent` asks the caster which opponent.
    startGame();
    Server_Card *hex = put(players[0], "Test Hex", ZoneNames::TABLE);
    ASSERT_NE(hex, nullptr);
    hex->setEnchantedPlayerId(players[0]->getPlayerId());
    Server_Card *mover = enter(players[0], "Curse Mover");
    ASSERT_NE(mover, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], offer, asked), Response::RespOk);
    const ServerInfo_Prompt ask = promptOf(asked);
    ASSERT_EQ(ask.kind(), ServerInfo_Prompt::PICK_PLAYER);
    EXPECT_EQ(ask.options_size(), 2); // the two opponents, not the caster
    EXPECT_EQ(optionForPlayer(ask, players[0]), -1);
    const int pick = optionForPlayer(ask, players[2]);
    ASSERT_GE(pick, 0);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], ask.prompt_id(), {unsigned(pick)}, done), Response::RespOk);
    EXPECT_EQ(hex->getEnchantedPlayerId(), players[2]->getPlayerId());

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(hex->getEnchantedPlayerId(), players[0]->getPlayerId());
}

TEST_F(AttachNonSpellTest, TheChooserOfAnAttachChoiceIsAskedInsteadOfTheCaster)
{
    // ATTACH-CHOOSER: `Chooser$ TriggeredCardController` asks the controller of the triggering card, not the
    // controller of the Aura that runs the Attach (Kudzu / Steam Vines).
    startGame();
    Server_Card *hostA = put(players[0], "Forest", ZoneNames::TABLE);
    Server_Card *hostB = put(players[1], "Forest", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Chooser Aura", ZoneNames::TABLE);
    ASSERT_NE(aura, nullptr);
    ASSERT_NE(hostA, nullptr);
    ASSERT_NE(hostB, nullptr);
    Command_AttachCard attach;
    attach.set_start_zone(ZoneNames::TABLE);
    attach.set_card_id(aura->getId());
    attach.set_target_player_id(players[0]->getPlayerId());
    attach.set_target_zone(ZoneNames::TABLE);
    attach.set_target_card_id(hostA->getId());
    ResponseContainer rc(0);
    GameEventStorage attached;
    ASSERT_EQ(players[0]->cmdAttachCard(attach, rc, attached), Response::RespOk);
    ASSERT_EQ(aura->getParentCard(), hostA);

    ASSERT_NE(enter(players[1], "Test Creature Kilo"), nullptr);
    Server_Card *offer = offerOn(players[0]); // the Aura's controller controls the trigger
    ASSERT_NE(offer, nullptr);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], offer, asked), Response::RespOk);
    const ServerInfo_Prompt ask = promptOf(asked);
    ASSERT_EQ(ask.kind(), ServerInfo_Prompt::PICK_CARDS);
    const int pick = optionFor(ask, hostB);
    ASSERT_GE(pick, 0);

    // The prompt belongs to the land's controller: that player answers, and the Aura moves to their land.
    GameEventStorage done;
    ASSERT_EQ(answer(players[1], ask.prompt_id(), {unsigned(pick)}, done), Response::RespOk);
    EXPECT_EQ(aura->getParentCard(), hostB);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(aura->getParentCard(), hostA);
}

TEST_F(AttachNonSpellTest, AnAuraIsAttachedToATargetedLand)
{
    // ATTACH-NONCREATURE: an Aura on a non-creature permanent, judged by its Enchant restriction.
    startGame();
    Server_Card *growth = put(players[0], "Test Aura India", ZoneNames::TABLE);
    Server_Card *forest = put(players[0], "Forest", ZoneNames::TABLE);
    ASSERT_NE(growth, nullptr);
    Server_Card *binder = enter(players[0], "Land Binder");
    ASSERT_NE(binder, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(arrow(players[0], offer, forest), Response::RespOk);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(growth->getParentCard(), forest);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(growth->getParentCard(), nullptr);
}

TEST_F(AttachNonSpellTest, AnEquipmentCantBeAttachedToAPlayer)
{
    startGame();
    Server_Card *sword = put(players[0], "Test Equipment Foxtrot", ZoneNames::TABLE);
    ASSERT_NE(sword, nullptr);
    Server_Card *bearer = enter(players[0], "Sword Bearer");
    ASSERT_NE(bearer, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(arrowToPlayer(players[0], offer, players[1]), Response::RespOk);
    EXPECT_NE(resolve(players[0], offer), Response::RespOk); // an Equipment has no player to be attached to
    EXPECT_EQ(sword->getParentCard(), nullptr);
}

TEST_F(AttachNonSpellTest, AnAuraMovedToTheBattlefieldChoosesAHostAndAttaches)
{
    // AURA-HOST (CR 303.4f): an Aura entering without being cast chooses a legal Enchant host as it enters.
    startGame();
    Server_Card *bears = put(players[0], "Test Creature Kilo", ZoneNames::TABLE);
    ASSERT_NE(bears, nullptr);
    ServerInfo_Prompt ask;
    Server_Card *aura = enter(players[0], "Test Aura Echo", &ask);
    ASSERT_NE(aura, nullptr);
    ASSERT_EQ(ask.kind(), ServerInfo_Prompt::PICK_CARDS);
    const int pick = optionFor(ask, bears);
    ASSERT_GE(pick, 0);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], ask.prompt_id(), {unsigned(pick)}, done), Response::RespOk);
    EXPECT_EQ(aura->getParentCard(), bears);
}

TEST_F(AttachNonSpellTest, ACurseMovedToTheBattlefieldChoosesAPlayer)
{
    // AURA-HOST: `K:Enchant:Player` offers players: every one at the table for `Player`.
    startGame();
    ServerInfo_Prompt ask;
    Server_Card *hex = enter(players[0], "Test Hex", &ask);
    ASSERT_NE(hex, nullptr);
    ASSERT_EQ(ask.kind(), ServerInfo_Prompt::PICK_PLAYER);
    EXPECT_EQ(ask.options_size(), 3);
    const int pick = optionForPlayer(ask, players[2]);
    ASSERT_GE(pick, 0);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], ask.prompt_id(), {unsigned(pick)}, done), Response::RespOk);
    EXPECT_EQ(hex->getEnchantedPlayerId(), players[2]->getPlayerId());
    EXPECT_EQ(hex->getParentCard(), nullptr);
}

TEST_F(AttachNonSpellTest, AnAuraWithNoLegalHostIsLeftUnattached)
{
    startGame();
    ServerInfo_Prompt ask;
    Server_Card *aura = enter(players[0], "Test Aura Echo", &ask);
    ASSERT_NE(aura, nullptr);
    EXPECT_EQ(ask.options_size(), 0); // no creature to enchant: nothing to ask
    EXPECT_EQ(aura->getParentCard(), nullptr);
}

TEST_F(AttachNonSpellTest, WithAutomationOffNothingIsOfferedAndAttachingByHandWorks)
{
    startGame(false);
    Server_Card *isamaru = put(players[0], "Test Creature Golf", ZoneNames::TABLE);
    Server_Card *coat = enter(players[0], "Test Equipment Alpha");
    ASSERT_NE(coat, nullptr);
    EXPECT_EQ(offerOn(players[0]), nullptr);
    Command_AttachCard attach;
    attach.set_start_zone(ZoneNames::TABLE);
    attach.set_card_id(coat->getId());
    attach.set_target_player_id(players[0]->getPlayerId());
    attach.set_target_zone(ZoneNames::TABLE);
    attach.set_target_card_id(isamaru->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdAttachCard(attach, rc, ges), Response::RespOk);
    EXPECT_EQ(coat->getParentCard(), isamaru);
}

} // namespace
