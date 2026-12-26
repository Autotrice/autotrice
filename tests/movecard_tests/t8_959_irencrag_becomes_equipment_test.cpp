/** @file t8_959_irencrag_becomes_equipment_test.cpp
 *  @brief t8-959: a permanent Animate that becomes an Equipment with Equip and an Equipped +N/+N static
 *         (The Irencrag shape). Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_lost_abilities.h"
#include "game/server_player.h"
#include "game/server_pt_statics.h"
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
#include <libcockatrice/protocol/pb/game_commands.pb.h>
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
    {"hero", "Name:Test Hero\nManaCost:2 W\nTypes:Legendary Creature Human\nPT:2/2\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"rock", "Name:Test Rock\nManaCost:2\nTypes:Legendary Artifact\n"
             "A:AB$ Mana | Cost$ T | Produced$ C | SpellDescription$ Add {C}.\n"
             "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl+Legendary | "
             "TriggerZones$ Battlefield | Execute$ Become | TriggerDescription$ may become\n"
             "SVar:Become:DB$ Animate | RemoveAllAbilities$ True | Keywords$ Equip:3 | staticAbilities$ EquipPump | "
             "Defined$ Self | Name$ Test Blade | Types$ Legendary,Artifact,Equipment | Duration$ Permanent | "
             "Optional$ True | OptionQuestion$ TARGETS become a blade.\n"
             "SVar:EquipPump:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddPower$ 3 | "
             "AddToughness$ 3 | Description$ Equipped creature gets +3/+3.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Hero", "Test Bear", "Test Rock"}) {
        for (int i = 0; i < 8; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class T8959IrencragTest : public ::testing::Test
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
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Takes the first card called @p name from hand or library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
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

    /// Returns the offered-trigger card on the stack (nullptr: none).
    Server_Card *triggerStack(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    /// Moves a card from hand onto the battlefield through the command (so enters triggers are offered).
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        if (!card) {
            return nullptr;
        }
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
        return card;
    }

    static Response::ResponseCode answerPrompt(Server_Player *player, unsigned promptId, unsigned option)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.add_option(option);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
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
};

} // namespace

TEST_F(T8959IrencragTest, ParseAcceptsTheEquippedPumpWithRemoveAllAbilities)
{
    const QMap<QString, QString> svars = {
        {"EquipPump",
         "Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddPower$ 3 | AddToughness$ 3"},
        {"LivePump", "Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddPower$ X"},
        {"GatedPump", "Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddPower$ 3 | CheckSVar$ X"},
        {"OtherPump", "Mode$ Continuous | AffectedDefined$ Targeted | Affected$ Creature | AddPower$ 3"}};
    const auto parse = [&](const char *name) {
        return rules::AnimateSpec::parse(
            rules::ScriptAbility::parse(
                QStringLiteral("DB$ Animate | RemoveAllAbilities$ True | Keywords$ Equip:3 | Defined$ Self | "
                               "Name$ Blade | Types$ Legendary,Artifact,Equipment | Duration$ Permanent | "
                               "Optional$ True | staticAbilities$ ") +
                QString::fromLatin1(name)),
            svars);
    };
    const rules::AnimateSpec ok = parse("EquipPump");
    EXPECT_TRUE(ok.unsupported.isEmpty()) << ok.unsupported.join(",").toStdString();
    EXPECT_EQ(ok.statics, QStringList{"EquipPump"});
    EXPECT_TRUE(ok.removeAllAbilities);
    EXPECT_EQ(ok.addPower, 0) << "the bonus is the equipped creature's, not the permanent's own";
    EXPECT_FALSE(ok.addsPtStatic);
    EXPECT_FALSE(parse("LivePump").unsupported.isEmpty());
    EXPECT_FALSE(parse("GatedPump").unsupported.isEmpty());
    EXPECT_FALSE(parse("OtherPump").unsupported.isEmpty());
}

TEST_F(T8959IrencragTest, CoverageNoLongerReportsStaticGrantsForTheCard)
{
    for (const auto &[path, text] : kScripts) {
        server.library.addScript(path, text);
    }
    const char *forge = std::getenv("FORGE_CARDSFOLDER");
    QFile real(QString::fromUtf8(forge ? forge : "") + QStringLiteral("/t/the_irencrag.txt"));
    const bool haveReal = forge && real.open(QIODevice::ReadOnly | QIODevice::Text);
    if (forge && !haveReal) {
        ADD_FAILURE() << "FORGE_CARDSFOLDER is set but the_irencrag.txt cannot be read: "
                      << real.fileName().toStdString();
    }
    if (haveReal) {
        server.library.addScript(QStringLiteral("the_irencrag"), QString::fromUtf8(real.readAll()));
    }
    for (const QString &name : {QStringLiteral("Test Rock"), QStringLiteral("The Irencrag")}) {
        if (name == QLatin1String("The Irencrag") && !haveReal) {
            continue;
        }
        const auto lookup = server.library.find(name);
        ASSERT_TRUE(lookup) << name.toStdString();
        const rules::FaceSupport support = rules::checkSupport(lookup.script->faces[lookup.face]);
        bool trigger = false;
        for (const rules::AbilitySupport &ability : support.abilities) {
            trigger = trigger || ability.source.startsWith(QLatin1String("T:"));
            EXPECT_TRUE(ability.supported)
                << ability.source.toStdString() << ": " << ability.reasons.join(",").toStdString();
        }
        EXPECT_TRUE(trigger) << name.toStdString();
    }
}

TEST_F(T8959IrencragTest, AcceptingBecomesAnEquipmentThatPumpsTheEquippedCreature)
{
    startGame();
    Server_Card *rock = put(players[0], "Test Rock", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(rock, nullptr);
    ASSERT_NE(bear, nullptr);
    const rules::CardScriptLibrary &lib = server.library;
    Server_Card *hero = enter(players[0], "Test Hero");
    ASSERT_NE(hero, nullptr);
    Server_Card *trigger = triggerStack(players[0]);
    ASSERT_NE(trigger, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the may is asked";
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::Confirm);
    ASSERT_EQ(answerPrompt(players[0], game->getPendingResolve()->promptId, 0), Response::RespOk);
    EXPECT_EQ(game->getEotBuffs().size(), 1);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    EXPECT_EQ(game->getEotBuffs().value(0).newName, QStringLiteral("Test Blade"));

    // It lost its mana ability with the other abilities: the removal is reported and the ability does not run.
    EXPECT_EQ(abilityLossOf(game, lib, rock).kind, AbilityLossKind::Lost);
    {
        Command_ActivateAbility act;
        act.set_card_id(rock->getId());
        act.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage actGes;
        EXPECT_NE(players[0]->cmdActivateAbility(act, rc, actGes), Response::RespOk);
        EXPECT_FALSE(rock->getTapped());
    }
    // Attached (by hand: Equip activation off a buff-granted keyword stays manual), it pumps the creature.
    rock->setParentCard(bear);
    GameEventStorage recompute;
    recomputePtStatics(game, lib, recompute);
    EXPECT_EQ(bear->getPT(), QStringLiteral("5/5")) << bear->getPT().toStdString();
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCard(hero->getId())->getPT(), QStringLiteral("2/2"));

    // Unattaching removes the bonus.
    rock->setParentCard(nullptr);
    GameEventStorage recompute2;
    recomputePtStatics(game, lib, recompute2);
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));
}

TEST_F(T8959IrencragTest, LeavingAndReturningDropsThePermanentBuffAndThePump)
{
    startGame();
    Server_Card *rock = put(players[0], "Test Rock", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(rock, nullptr);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(enter(players[0], "Test Hero"), nullptr);
    Server_Card *trigger = triggerStack(players[0]);
    ASSERT_NE(trigger, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answerPrompt(players[0], game->getPendingResolve()->promptId, 0), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 1);

    // Out to the graveyard and back onto the battlefield: a new object, no longer an Equipment.
    GameEventStorage out;
    CardToMove move;
    move.set_card_id(rock->getId());
    ASSERT_EQ(players[0]->moveCard(out, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    EXPECT_EQ(game->getEotBuffs().size(), 0);
    // The object that left reads as its printed card again, not the Equipment it had become.
    const QList<Server_Card *> graveCards = zone(players[0], ZoneNames::GRAVE)->getCards();
    ASSERT_FALSE(graveCards.isEmpty());
    EXPECT_EQ(graveCards.last()->getName(), QStringLiteral("Test Rock"));
    EXPECT_EQ(abilityLossOf(game, server.library, graveCards.last()).kind, AbilityLossKind::None);
    Server_Card *back = put(players[0], "Test Rock", ZoneNames::TABLE);
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(back->getName(), QStringLiteral("Test Rock"));
    EXPECT_EQ(abilityLossOf(game, server.library, back).kind, AbilityLossKind::None);
    GameEventStorage recompute;
    recomputePtStatics(game, server.library, recompute);
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));
}

TEST_F(T8959IrencragTest, DecliningChangesNothing)
{
    startGame();
    Server_Card *rock = put(players[0], "Test Rock", ZoneNames::TABLE);
    ASSERT_NE(rock, nullptr);
    ASSERT_NE(enter(players[0], "Test Hero"), nullptr);
    Server_Card *trigger = triggerStack(players[0]);
    ASSERT_NE(trigger, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answerPrompt(players[0], game->getPendingResolve()->promptId, 1), Response::RespOk);
    EXPECT_EQ(game->getEotBuffs().size(), 0);
    EXPECT_TRUE(rock->getParentCard() == nullptr);
    EXPECT_EQ(abilityLossOf(game, server.library, rock).kind, AbilityLossKind::None);
}

TEST_F(T8959IrencragTest, UndoingTheResolveRestoresTheArtifactAndDropsThePump)
{
    startGame();
    Server_Card *rock = put(players[0], "Test Rock", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(rock, nullptr);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(enter(players[0], "Test Hero"), nullptr);
    Server_Card *trigger = triggerStack(players[0]);
    ASSERT_NE(trigger, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answerPrompt(players[0], game->getPendingResolve()->promptId, 0), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    rock->setParentCard(bear);
    GameEventStorage recompute;
    recomputePtStatics(game, server.library, recompute);
    ASSERT_EQ(bear->getPT(), QStringLiteral("5/5"));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->getEotBuffs().size(), 0);
    GameEventStorage recompute2;
    recomputePtStatics(game, server.library, recompute2);
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));
}
