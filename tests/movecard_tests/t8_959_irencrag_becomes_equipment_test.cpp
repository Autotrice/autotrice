/** @file t8_959_irencrag_becomes_equipment_test.cpp
 *  @brief t8-959: The Irencrag becomes Everflame, Heroes' Legacy. Its Animate gives the Equipment `Equip:3` and
 *         "Equipped creature gets +3/+3" and takes every other ability away. The granted Equip is activated like a
 *         printed one (the buff is read for its Equip keywords), the granted static pumps the equipped creature, the
 *         Equipment loses its mana ability (CR 613.1f), and undoing each step restores the board.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_granted_abilities.h"
#include "game/server_lost_abilities.h"
#include "game/server_move_card_struct.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QString>
#include <cstdlib>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

const char *kPump = "Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddPower$ 3 | AddToughness$ 3";

// The Forge script of The Irencrag, as shipped.
const char *kIrencrag =
    "Name:The Irencrag\nManaCost:2\nTypes:Legendary Artifact\n"
    "A:AB$ Mana | Cost$ T | Produced$ C | SpellDescription$ Add {C}.\n"
    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl+Legendary | "
    "TriggerZones$ Battlefield | Execute$ EverFlameCopy | TriggerDescription$ Whenever a legendary creature you "
    "control enters, you may have CARDNAME become a legendary Equipment artifact named Everflame, Heroes' Legacy.\n"
    "SVar:EverFlameCopy:DB$ Animate | RemoveAllAbilities$ True | Keywords$ Equip:3 | staticAbilities$ EquipPump | "
    "Defined$ Self | Name$ Everflame, Heroes' Legacy | Types$ Legendary,Artifact,Equipment | Duration$ Permanent | "
    "Optional$ True | OptionQuestion$ TARGETS become a legendary Equipment artifact named Everflame, Heroes' Legacy.\n"
    "SVar:EquipPump:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddPower$ 3 | AddToughness$ 3 "
    "| "
    "Description$ Equipped creature gets +3/+3.\n";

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

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"The Irencrag", "Test Legend", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class IrencragTest : public ::testing::Test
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
        server.library.addScript("irencrag", kIrencrag);
        server.library.addScript("legend", "Name:Test Legend\nManaCost:2 R\nTypes:Legendary Creature Human\nPT:2/2\n");
        server.library.addScript("bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n");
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
                        if (name == QLatin1String("Test Bear") || name == QLatin1String("Test Legend")) {
                            moved->setPT(QStringLiteral("2/2")); // the server reads P/T from the client's card database
                        }
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// A client's Command_MoveCard of @p card from hand to the battlefield.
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// The prompt the resolve stopped to ask (the Optional$ yes/no), or an empty one.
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

    /// Resolves @p offer and answers its "you may" question: option 0 is yes, 1 is no.
    static void resolveAnswering(Server_Player *player, Server_Card *offer, unsigned option)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(offer->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdResolveCard(cmd, rc, ges), Response::RespOk);
        const ServerInfo_Prompt may = promptOf(ges);
        ASSERT_EQ(may.kind(), ServerInfo_Prompt::CONFIRM) << "Optional$ True asks first";
        Command_PromptResponse answer;
        answer.set_prompt_id(may.prompt_id());
        answer.add_option(option);
        ResponseContainer rc2(0);
        GameEventStorage ges2;
        ASSERT_EQ(player->cmdPromptResponse(answer, rc2, ges2), Response::RespOk);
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

    static Server_Card *stackTop(Server_Player *player)
    {
        const QList<Server_Card *> cards = player->getZones().value(ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    void recompute()
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
    }

    /// The Irencrag on the battlefield, then a legendary creature entering: the Animate has been resolved.
    void becomeEquipment(Server_Card *&crag, Server_Card *&legend)
    {
        crag = enter(players[0], "The Irencrag");
        ASSERT_NE(crag, nullptr);
        legend = enter(players[0], "Test Legend");
        ASSERT_NE(legend, nullptr);
        Server_Card *offer = stackTop(players[0]);
        ASSERT_NE(offer, nullptr);
        ASSERT_TRUE(offer->isOfferedTrigger());
        resolveAnswering(players[0], offer, 0);
        recompute();
    }
};

} // namespace

// The failing-first test of the roadmap: the granted Equip {3} is activated (not a setParentCard), attaches, pumps
// +3/+3, and undo restores.
TEST_F(IrencragTest, TheGrantedEquipIsActivatedAttachesAndPumpsThree)
{
    startGame();
    Server_Card *crag = nullptr;
    Server_Card *legend = nullptr;
    becomeEquipment(crag, legend);
    ASSERT_NE(crag, nullptr);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    recompute();
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));

    const QList<GrantedActivatedAbility> granted = grantedAbilitiesOf(game, server.library, crag);
    ASSERT_EQ(granted.size(), 1);
    EXPECT_EQ(granted[0].line.api, QStringLiteral("Attach"));
    EXPECT_EQ(granted[0].line.param(QStringLiteral("Cost")), QStringLiteral("3"));

    Command_ActivateAbility cmd;
    cmd.set_card_id(crag->getId());
    cmd.set_ability_key(granted[0].key.toStdString());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    Server_Card *token = stackTop(players[0]);
    ASSERT_NE(token, nullptr);
    EXPECT_TRUE(token->isOfferedAbility() || token->isOfferedTrigger());
    EXPECT_EQ(crag->getParentCard(), nullptr) << "nothing moves until the ability resolves";

    ASSERT_EQ(arrow(players[0], token, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], token), Response::RespOk);
    EXPECT_EQ(crag->getParentCard(), bear);
    recompute();
    EXPECT_EQ(bear->getPT(), QStringLiteral("5/5"));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    recompute();
    EXPECT_EQ(crag->getParentCard(), nullptr);
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));
}

TEST_F(IrencragTest, UnattachingRemovesThePump)
{
    startGame();
    Server_Card *crag = nullptr;
    Server_Card *legend = nullptr;
    becomeEquipment(crag, legend);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    const QList<GrantedActivatedAbility> granted = grantedAbilitiesOf(game, server.library, crag);
    ASSERT_EQ(granted.size(), 1);
    Command_ActivateAbility cmd;
    cmd.set_card_id(crag->getId());
    cmd.set_ability_key(granted[0].key.toStdString());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    Server_Card *token = stackTop(players[0]);
    ASSERT_EQ(arrow(players[0], token, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], token), Response::RespOk);
    recompute();
    ASSERT_EQ(bear->getPT(), QStringLiteral("5/5"));
    // The equipped creature leaving the battlefield unattaches the Equipment (CR 301.5c).
    GameCommand move;
    auto *mc = move.MutableExtension(Command_MoveCard::ext);
    mc->set_start_player_id(players[0]->getPlayerId());
    mc->set_start_zone(ZoneNames::TABLE);
    mc->mutable_cards_to_move()->add_card()->set_card_id(bear->getId());
    mc->set_target_player_id(players[0]->getPlayerId());
    mc->set_target_zone(ZoneNames::GRAVE);
    mc->set_x(0);
    mc->set_y(0);
    ResponseContainer rc2(0);
    GameEventStorage ges2;
    ASSERT_EQ(players[0]->processGameCommand(move, rc2, ges2), Response::RespOk);
    recompute();
    EXPECT_EQ(crag->getParentCard(), nullptr);
}

TEST_F(IrencragTest, TheEquipmentLosesItsManaAbility)
{
    startGame();
    Server_Card *crag = nullptr;
    Server_Card *legend = nullptr;
    becomeEquipment(crag, legend);
    ASSERT_NE(crag, nullptr);
    // CR 613.1f: "loses all other abilities" takes the printed {T}: Add {C}; the granted Equip is made after it.
    const AbilityLoss loss = abilityLossOf(game, server.library, crag);
    EXPECT_NE(loss.kind, AbilityLossKind::None);
    EXPECT_TRUE(grantedManaOf(game, server.library, crag).lines.isEmpty());
}

TEST_F(IrencragTest, DecliningTheOptionalAnimateLeavesTheArtifact)
{
    startGame();
    Server_Card *crag = enter(players[0], "The Irencrag");
    ASSERT_NE(crag, nullptr);
    enter(players[0], "Test Legend");
    Server_Card *offer = stackTop(players[0]);
    ASSERT_NE(offer, nullptr);
    resolveAnswering(players[0], offer, 1);
    recompute();
    EXPECT_EQ(crag->getName(), QStringLiteral("The Irencrag"));
    EXPECT_TRUE(grantedAbilitiesOf(game, server.library, crag).isEmpty());
}

// The Animate line itself parses as supported: the Equip is activatable and the pump is read.
TEST(T8959Irencrag, AnimateGrantingEquipAndAnEquippedPumpIsSupported)
{
    const QMap<QString, QString> svars = {{"EquipPump", QString::fromLatin1(kPump)}};
    const rules::AnimateSpec spec = rules::AnimateSpec::parse(
        rules::ScriptAbility::parse(QStringLiteral(
            "DB$ Animate | RemoveAllAbilities$ True | Keywords$ Equip:3 | staticAbilities$ EquipPump | Defined$ Self | "
            "Name$ Blade | Types$ Legendary,Artifact,Equipment | Duration$ Permanent | Optional$ True")),
        svars);
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.keywords, QStringList{QStringLiteral("Equip:3")});
    EXPECT_EQ(spec.statics, QStringList{QStringLiteral("EquipPump")});
}

// What stays refused is refused for a named reason, not because some other line of the card is unsupported.
TEST(T8959Irencrag, ANonConstantEquippedPumpStaysManual)
{
    const QMap<QString, QString> svars = {{"EquipPump",
                                           "Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | "
                                           "AddPower$ X | AddToughness$ 3"},
                                          {"X", "Count$Valid Creature.YouCtrl"}};
    const rules::AnimateSpec spec = rules::AnimateSpec::parse(
        rules::ScriptAbility::parse(QStringLiteral(
            "DB$ Animate | Keywords$ Equip:3 | staticAbilities$ EquipPump | Defined$ Self | Duration$ Permanent")),
        svars);
    EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("grants:staticAbilities")))
        << spec.unsupported.join(",").toStdString();
}

TEST(T8959Irencrag, AnEquipThatIsNotAutomatedStaysManual)
{
    const rules::AnimateSpec spec = rules::AnimateSpec::parse(
        rules::ScriptAbility::parse(
            QStringLiteral("DB$ Animate | Keywords$ Equip:2:Creature.YouCtrl:creature you control:ReduceCost$ Y:T | "
                           "Defined$ Self | Duration$ Permanent")),
        {});
    EXPECT_EQ(spec.unsupported,
              QStringList({QStringLiteral("keyword:Equip:2:Creature.YouCtrl:creature you control:ReduceCost$ Y:T")}))
        << spec.unsupported.join(",").toStdString();
}

TEST(T8959Irencrag, TheRealCardsAnimateIsSupportedAndItsOnlyUnsupportedLineIsNamed)
{
    const char *forge = std::getenv("FORGE_CARDSFOLDER");
    if (!forge) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    QFile real(QString::fromUtf8(forge) + QStringLiteral("/t/the_irencrag.txt"));
    ASSERT_TRUE(real.open(QIODevice::ReadOnly | QIODevice::Text)) << real.fileName().toStdString();
    rules::CardScriptLibrary library;
    library.addScript(QStringLiteral("the_irencrag"), QString::fromUtf8(real.readAll()));
    const auto lookup = library.find(QStringLiteral("The Irencrag"));
    ASSERT_TRUE(lookup);
    const rules::CardFace &face = lookup.script->faces[lookup.face];
    const rules::AnimateSpec spec = rules::AnimateSpec::parse(
        rules::ScriptAbility::parse(face.svars.value(QStringLiteral("EverFlameCopy"))), face.svars);
    EXPECT_EQ(spec.unsupported, QStringList()) << spec.unsupported.join(",").toStdString();
}
