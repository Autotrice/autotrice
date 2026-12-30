/** @file train_t5a_defcard_memory_zone_forms_b_test.cpp
 *  @brief t5a-defcard-memory-zone-forms-b: memory tokens outside their allow lists. `AttachedTo` reads the host,
 *         `RememberedLKI` the card an earlier link remembered after it moved, `ExiledWithSource` what the source
 *         exiled, and Debuff reads every card-valued memory form the shared resolver knows. Made-up scripts.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/player_spec.h>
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
    // AttachedTo names the host the Aura is attached to.
    {"aura", "Name:Test Host Pumper\nManaCost:G\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
             "A:AB$ Pump | Cost$ 0 | Defined$ AttachedTo | NumAtt$ 1 | NumDef$ 1\n"},
    // RememberedLKI names a remembered card kept on the source, read from the graveyard. The trigger is the
    // memory writer that lets the face keep remembered cards between resolves.
    {"memory_well", "Name:Test Memory Well\nManaCost:2\nTypes:Artifact\n"
                    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                    "Execute$ TrigRemember\n"
                    "SVar:TrigRemember:DB$ Pump | Defined$ Self | NumAtt$ 0 | RememberPumped$ True\n"
                    "A:AB$ ChangeZone | Cost$ 0 | Defined$ RememberedLKI | Origin$ Graveyard | "
                    "Destination$ Hand\n"},

    // Debuff reads a remembered creature, not only Self / Targeted / TriggeredAttacker.
    {"pump_debuffer", "Name:Test Pump Debuffer\nManaCost:1 U\nTypes:Instant\n"
                      "A:SP$ Pump | ValidTgts$ Creature | KW$ Flying | RememberPumped$ True | "
                      "SubAbility$ DBDebuff\n"
                      "SVar:DBDebuff:DB$ Debuff | Defined$ Remembered | Keywords$ Flying\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Host Pumper", "Test Memory Well", "Test Pump Debuffer"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DefcardMemoryZoneFormsBTest : public ::testing::Test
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
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name);
    }

    /// Takes the first card called @p name from hand or library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size(); ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                    CardToMove cardMove;
                    cardMove.set_card_id(i); // the library addresses cards by position
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                        if (!before.contains(moved)) {
                            inHand = moved;
                        }
                    }
                    break;
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return move(player, inHand, to);
    }

    /// Moves a card with a client's Command_MoveCard, so the server recomputes afterwards.
    static Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *from, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(from->getZone()->getName().toStdString());
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// The named card in hand, moved there from the library when it is still there.
    static Server_Card *toHand(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < deck.size(); ++i) {
            if (deck[i]->getName() == name) {
                CardToMove cardMove;
                cardMove.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                           zone(player, ZoneNames::HAND), 0, 0),
                          Response::RespOk);
                for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                    if (moved->getName() == name) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Puts the named spell in hand, then casts it onto the stack.
    static Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_Card *card = toHand(player, name);
        if (!card) {
            return nullptr;
        }
        CardToMove cardMove;
        cardMove.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(
            player->moveCard(ges, zone(player, ZoneNames::HAND), {&cardMove}, zone(player, ZoneNames::STACK), 0, 0),
            Response::RespOk);
        return zone(player, ZoneNames::STACK)->getCards().last();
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

    static Server_Card *activate(Server_Player *player, Server_Card *card, int index)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        const QList<Server_Card *> stack = zone(player, ZoneNames::STACK)->getCards();
        return stack.isEmpty() ? nullptr : stack.last();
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
};

/// A memory token parses to the kind of the reader that already knows it.
TEST(DefcardMemoryZoneFormsBSpecTest, MemorySynonymsParseToTheirSharedReaders)
{
    using Kind = rules::DefinedSpec::Kind;
    EXPECT_EQ(rules::DefinedSpec::parse("RememberedLKI").kind, Kind::Remembered);
    EXPECT_EQ(rules::DefinedSpec::parse("DelayTriggerRememberedLKI").kind, Kind::Remembered);
    EXPECT_EQ(rules::DefinedSpec::parse("SacrificedCards").kind, Kind::Sacrificed);
    EXPECT_EQ(rules::DefinedSpec::parse("Discarded").kind, Kind::DiscardedCards);
    EXPECT_EQ(rules::DefinedSpec::parse("ExiledWithSource").kind, Kind::ExiledWith);
    EXPECT_EQ(rules::DefinedSpec::parse("CorrectedSelf").kind, Kind::Self);
    EXPECT_EQ(rules::DefinedSpec::parse("Effect.Self").kind, Kind::Self);
    EXPECT_TRUE(rules::DefinedSpec::parse("Effect.Self").effectSource);
    EXPECT_EQ(rules::DefinedSpec::parse("AttachedTo").kind, Kind::AttachedTo);
    EXPECT_TRUE(rules::DefinedSpec::parse("AttachedTo").isSupported());
}

TEST(DefcardMemoryZoneFormsBSpecTest, AttachedToKeepsItsHostSelector)
{
    const rules::DefinedSpec targeted = rules::DefinedSpec::parse("AttachedTo Targeted.Aura");
    EXPECT_EQ(targeted.kind, rules::DefinedSpec::AttachedTo);
    EXPECT_TRUE(targeted.isSupported());
    EXPECT_EQ(targeted.reasons("Attach", false), QStringList{});
    // A host filter the selector parser can't read stays manual, naming the unreadable part.
    const rules::DefinedSpec unreadable = rules::DefinedSpec::parse("AttachedTo Creature.Bogus$Prop");
    EXPECT_FALSE(unreadable.isSupported());
    EXPECT_TRUE(unreadable.reasons("Attach", false).contains(QStringLiteral("valid:Bogus$Prop")));
}

TEST(DefcardMemoryZoneFormsBSpecTest, MemorySynonymsKeepTheApiAllowLists)
{
    // Exiled-with cards are moved by ChangeZone; Play's own reader does not know the ExiledWithSource spelling yet.
    EXPECT_TRUE(rules::DefinedSpec::parse("ExiledWithSource").reasons("ChangeZone", false).isEmpty());
    EXPECT_EQ(rules::DefinedSpec::parse("ExiledWithSource").reasons("Play", false),
              QStringList{QStringLiteral("defined:Play.ExiledWithSource")});
    EXPECT_EQ(rules::DefinedSpec::parse("ExiledWithSource").reasons("Pump", false),
              QStringList{QStringLiteral("defined:Pump.ExiledWithSource")});
    // A discarded card is read by the move that follows the discard.
    EXPECT_TRUE(rules::DefinedSpec::parse("Discarded").reasons("ChangeZone", false).isEmpty());
    EXPECT_EQ(rules::DefinedSpec::parse("Discarded").reasons("Destroy", false),
              QStringList{QStringLiteral("defined:Destroy.Discarded")});
}

TEST(DefcardMemoryZoneFormsBSpecTest, PlayerControlsEnchantmentParses)
{
    const rules::PlayerSpec enchantment = rules::PlayerSpec::parse("Player.controlsEnchantment");
    EXPECT_EQ(enchantment.kind, rules::PlayerSpec::Kind::ControlsPermanent);
    EXPECT_TRUE(enchantment.selector.unsupported.isEmpty());
    // The board scan reads combat references, so an attacking player form parses.
    const rules::PlayerSpec attacker =
        rules::PlayerSpec::parse("Player.Opponent+controlsCreature.Creature.attacking You");
    EXPECT_EQ(attacker.kind, rules::PlayerSpec::Kind::ControlsCreature);
    EXPECT_TRUE(attacker.selector.unsupported.isEmpty()) << attacker.selector.unsupported.join(", ").toStdString();
}

TEST_F(DefcardMemoryZoneFormsBTest, AttachedToNamesTheHostTheSourceIsAttachedTo)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Host Pumper", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(aura, nullptr);
    aura->setParentCard(bear);
    ASSERT_EQ(aura->getParentCard(), bear);

    Server_Card *token = activate(players[0], aura, 0);
    ASSERT_NE(token, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QString("3/3")) << refusalOf(ges).toStdString();
}

TEST_F(DefcardMemoryZoneFormsBTest, RememberedLKIReadsTheCardTheSourceKeepsRemembered)
{
    startGame();
    Server_Card *well = put(players[0], "Test Memory Well", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(well, nullptr);
    ASSERT_NE(bear, nullptr);
    well->setRemembered({bear}, {}, true);

    Server_Card *token = activate(players[0], well, 0);
    ASSERT_NE(token, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::HAND)) << refusalOf(ges).toStdString();
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::GRAVE));
}

TEST_F(DefcardMemoryZoneFormsBTest, DebuffReadsARememberedCreature)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = cast(players[0], "Test Pump Debuffer");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    bool removedFlying = false;
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        removedFlying = removedFlying || buff.removeKeywords.contains("Flying");
    }
    EXPECT_TRUE(removedFlying) << refusalOf(ges).toStdString();
}

} // namespace
