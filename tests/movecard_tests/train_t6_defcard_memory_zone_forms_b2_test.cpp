/** @file train_t6_defcard_memory_zone_forms_b2_test.cpp
 *  @brief t6-defcard-memory-zone-forms-b2: memory tokens outside their allow lists, second pass. `Self.<selector>`
 *         and `Card.Self` are the effect's own card, filtered; Animate names its subject with any card form the
 *         shared reader resolves (`Targeted.<selector>`, `Self.<selector>`, `RememberedLKI`, `Valid <selector>`);
 *         and TapOrUntap reads the memory forms (ChosenCard, Equipped) through the shared resolver. Made-up scripts.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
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
    // Animate names a filtered target (Azure Beastbinder's `Defined$ Targeted.Creature`): the earlier Pump link
    // draws the arrow, the Animate keeps only the target cards matching Creature.
    {"target_animator", "Name:Test Target Animator\nManaCost:1\nTypes:Sorcery\n"
                        "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ 0 | SubAbility$ DBAnimate\n"
                        "SVar:DBAnimate:DB$ Animate | Defined$ Targeted.Creature | Power$ 3 | Toughness$ 3\n"},
    // Animate names itself only while it isn't a creature (Iron Man Armor's `Defined$ Self.nonCreature`).
    {"equipment_animator", "Name:Test Equipment Animator\nManaCost:1\nTypes:Artifact Equipment\n"
                           "A:AB$ Animate | Cost$ 0 | Defined$ Self.nonCreature | Power$ 1 | Toughness$ 1 | "
                           "Types$ Creature,Artifact,Construct\n"},
    // TapOrUntap names the card a ChooseCard link kept on the source (Faerie Dragon's `Defined$ ChosenCard`).
    {"chosen_tapper", "Name:Test Chosen Tapper\nManaCost:2\nTypes:Artifact\n"
                      "A:AB$ TapOrUntap | Cost$ 0 | Defined$ ChosenCard\n"},
    // TapOrUntap names the host of an Equipment (Sword of the Paruns' `Defined$ Equipped`).
    {"host_tapper", "Name:Test Host Tapper\nManaCost:1\nTypes:Artifact Equipment\n"
                    "A:AB$ TapOrUntap | Cost$ 0 | Defined$ Equipped\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Target Animator", "Test Equipment Animator", "Test Chosen Tapper", "Test Host Tapper"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DefcardMemoryZoneFormsB2Test : public ::testing::Test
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
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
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

    /// Puts the named spell in hand, then casts it onto the stack.
    static Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_Card *card = nullptr;
        for (Server_Card *candidate : zone(player, ZoneNames::HAND)->getCards()) {
            if (candidate->getName() == name) {
                card = candidate;
            }
        }
        if (!card) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size() && !card; ++i) {
                if (deck[i]->getName() == name) {
                    CardToMove cardMove;
                    cardMove.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                        if (moved->getName() == name) {
                            card = moved;
                        }
                    }
                }
            }
        }
        if (!card) {
            ADD_FAILURE() << "no " << name.toStdString();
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
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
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

    /// Answers the open prompt with option @p index.
    void answer(Server_Player *player, int index)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        ASSERT_NE(prompt, nullptr);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt->promptId);
        cmd.add_option(index);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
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

/// `Self.<selector>` is the effect's own card, kept only when it matches; `Card.Self` is the same bare form.
TEST(DefcardMemoryZoneFormsB2SpecTest, SelfKeepsItsSelector)
{
    using Kind = rules::DefinedSpec::Kind;
    const rules::DefinedSpec filtered = rules::DefinedSpec::parse("Self.nonCreature");
    EXPECT_EQ(filtered.kind, Kind::Self);
    EXPECT_TRUE(filtered.isSupported());
    // A filter that names only properties is read as if written after `Card`. Since #2197 the selector itself reads a
    // bare property as `Card.<prop>`, so the source keeps the text as written.
    EXPECT_EQ(filtered.selector.source, QStringLiteral("nonCreature"));
    EXPECT_TRUE(filtered.selector.unsupported.isEmpty());
    EXPECT_TRUE(filtered.reasons("Animate", false).isEmpty());
    EXPECT_EQ(rules::DefinedSpec::parse("Card.Self").kind, Kind::Self);
    // A selector the parser can't read keeps the form manual.
    EXPECT_FALSE(rules::DefinedSpec::parse("Self.Bogus$Prop").isSupported());
}

/// Animate names its subject with every card form the shared reader resolves.
TEST(DefcardMemoryZoneFormsB2SpecTest, AnimateReadsTheSharedMemoryForms)
{
    for (const char *form : {"Targeted.Creature", "Targeted.nonVehicle", "Targeted.nonCreature+nonVehicle",
                             "Targeted.!Creature", "Self.nonCreature", "RememberedLKI"}) {
        const rules::ScriptAbility link = rules::ScriptAbility::parse(
            QStringLiteral("AB$ Animate | Defined$ %1 | Power$ 1 | Toughness$ 1").arg(QString::fromLatin1(form)));
        const rules::AnimateSpec spec = rules::AnimateSpec::parse(link, {});
        EXPECT_TRUE(spec.isSupported()) << form << ": " << spec.unsupported.join(", ").toStdString();
        EXPECT_TRUE(spec.defineMemory) << form;
    }
    // TopOfLibrary has no planned move here, so it stays manual.
    const rules::ScriptAbility top =
        rules::ScriptAbility::parse(QStringLiteral("AB$ Animate | Defined$ TopOfLibrary | Power$ 1"));
    EXPECT_FALSE(rules::AnimateSpec::parse(top, {}).isSupported());
}

/// TapOrUntap is a card-defined API: the shared reader judges its Defined$ forms.
TEST(DefcardMemoryZoneFormsB2SpecTest, TapOrUntapReadsCardForms)
{
    for (const char *form : {"ChosenCard", "Equipped"}) {
        const rules::ScriptAbility link =
            rules::ScriptAbility::parse(QStringLiteral("AB$ TapOrUntap | Defined$ %1").arg(QString::fromLatin1(form)));
        const rules::FaceSupport support = rules::checkSupport(rules::CardFace{.abilities = {link}});
        for (const rules::AbilitySupport &ability : support.abilities) {
            EXPECT_FALSE(ability.reasons.contains(QStringLiteral("defined:TapOrUntap.") + QString::fromLatin1(form)))
                << form << ": " << ability.reasons.join(", ").toStdString();
        }
    }
}

TEST_F(DefcardMemoryZoneFormsB2Test, AnimateKeepsTheMatchingTarget)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *spell = cast(players[0], "Test Target Animator");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QString("3/3")) << refusalOf(ges).toStdString();
}

TEST_F(DefcardMemoryZoneFormsB2Test, AnimateReadsSelfOnlyWhileItIsNotACreature)
{
    startGame();
    Server_Card *artifact = put(players[0], "Test Equipment Animator");
    ASSERT_NE(artifact, nullptr);
    const auto animateBuffs = [this, artifact]() {
        int count = 0;
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            count += buff.sourceName == artifact->getName() ? 1 : 0;
        }
        return count;
    };
    for (int activation = 0; activation < 2; ++activation) {
        Server_Card *token = activate(players[0], artifact, 0);
        ASSERT_NE(token, nullptr);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
        game->recomputeStatics(ges);
        // The first animation makes it a creature; the second `Self.nonCreature` names nothing.
        EXPECT_EQ(animateBuffs(), 1) << "activation " << activation;
    }
    EXPECT_EQ(artifact->getPT(), QString("1/1"));
}

TEST_F(DefcardMemoryZoneFormsB2Test, TapOrUntapTapsTheChosenCard)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *tapper = put(players[0], "Test Chosen Tapper");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(tapper, nullptr);
    tapper->setChosenCards({bear});
    ASSERT_FALSE(bear->getTapped());

    Server_Card *token = activate(players[0], tapper, 0);
    ASSERT_NE(token, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    if (game->getPendingResolve()) {
        answer(players[0], 0); // tap
    }
    EXPECT_TRUE(bear->getTapped()) << refusalOf(ges).toStdString();
}

TEST_F(DefcardMemoryZoneFormsB2Test, TapOrUntapTapsTheEquippedHost)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *equipment = put(players[0], "Test Host Tapper");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(equipment, nullptr);
    equipment->setParentCard(bear);
    ASSERT_EQ(equipment->getParentCard(), bear);
    ASSERT_FALSE(bear->getTapped());

    Server_Card *token = activate(players[0], equipment, 0);
    ASSERT_NE(token, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    if (game->getPendingResolve()) {
        answer(players[0], 0); // tap
    }
    EXPECT_TRUE(bear->getTapped()) << refusalOf(ges).toStdString();
}

} // namespace
