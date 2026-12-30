/** @file t8_534_haunt_test.cpp
 *  @brief t8-534 Haunt keyword slice: K:Haunt:<SVar> expands into the enters trigger, the dies trigger that exiles
 *         the card haunting a target creature, and the trigger the haunting card runs while it sits in exile when
 *         the haunted creature dies. Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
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

// Made-up cards in Forge syntax: the keyword line is exactly what the slice expands.
const char *kScripts[][2] = {
    {"haunter", "Name:Test Haunter\nManaCost:1 B\nTypes:Creature Spirit\nPT:2/2\nK:Haunt:TrigPing\n"
                "SVar:TrigPing:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"haunt_spell", "Name:Test Haunt Spell\nManaCost:1 B\nTypes:Sorcery\nK:Haunt:TrigPing\n"
                    "SVar:TrigPing:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"haunt_nosvar", "Name:Test Haunt Without SVar\nManaCost:1 B\nTypes:Creature Spirit\nPT:2/2\nK:Haunt:Missing\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Haunter", "Test Bear"}) {
        for (int i = 0; i < 6; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class HauntTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::DECK)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            if (cards[index]->getName() != name) {
                continue;
            }
            const QList<Server_Card *> before = zone(player, to)->getCards();
            CardToMove move;
            move.set_card_id(index); // hidden zones address a card by position
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, to), 0, 0),
                      Response::RespOk);
            for (Server_Card *moved : zone(player, to)->getCards()) {
                if (!before.contains(moved)) {
                    return moved;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Puts @p name onto @p player's hand and moves it onto the battlefield by a game command, so its enters
    /// triggers are offered.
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
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return zone(player, ZoneNames::TABLE)->getCard(card->getId());
    }

    /// Moves @p card from its controller's battlefield to the graveyard by a game command, offering its dies
    /// triggers.
    static void die(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(ZoneNames::TABLE);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(ZoneNames::GRAVE);
        move->set_x(0);
        move->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *from, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(from->getZone()->getName().toStdString());
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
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

    /// The haunt links the game holds as (haunted card id, exiled card).
    static QList<QPair<int, const Server_Card *>> hauntLinks(const Server_Game *game)
    {
        QList<QPair<int, const Server_Card *>> result;
        for (const EffectStatic &entry : game->getEffectStatics()) {
            if (!entry.hauntLink || entry.remembered.isEmpty()) {
                continue;
            }
            result.append({entry.sourceCardId, entry.remembered.first().card});
        }
        return result;
    }
};

} // namespace

TEST(T8HauntScript, ExpandsIntoEntryExileAndHauntTriggers)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:Test\nManaCost:1 B\nTypes:Creature Spirit\nPT:2/2\n"
                                                "K:Haunt:TrigPing\nSVar:TrigPing:DB$ GainLife | Defined$ You | "
                                                "LifeAmount$ 2\n"));
    const rules::CardFace &face = script.faces[0];
    ASSERT_EQ(face.triggers.size(), 3);
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("Origin")), QStringLiteral("Any"));
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("Destination")), QStringLiteral("Battlefield"));
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("ValidCard")), QStringLiteral("Card.Self"));
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("Execute")), QStringLiteral("TrigPing"));
    EXPECT_EQ(face.triggers[1].param(QStringLiteral("Destination")), QStringLiteral("Graveyard"));
    EXPECT_EQ(face.triggers[1].param(QStringLiteral("Execute")), QStringLiteral("HauntExile"));
    EXPECT_EQ(face.triggers[2].param(QStringLiteral("ValidCard")), QStringLiteral("Creature.HauntedBy"));
    EXPECT_EQ(face.triggers[2].param(QStringLiteral("TriggerZones")), QStringLiteral("Exile"));
    EXPECT_EQ(face.triggers[2].param(QStringLiteral("Execute")), QStringLiteral("TrigPing"));

    const rules::ScriptAbility exile = rules::ScriptAbility::parse(face.svars.value(QStringLiteral("HauntExile")));
    EXPECT_EQ(exile.api, QStringLiteral("ChangeZone"));
    EXPECT_EQ(exile.param(QStringLiteral("Defined")), QStringLiteral("TriggeredNewCardLKICopy"));
    EXPECT_EQ(exile.param(QStringLiteral("Origin")), QStringLiteral("Graveyard"));
    EXPECT_EQ(exile.param(QStringLiteral("Destination")), QStringLiteral("Exile"));
    EXPECT_EQ(exile.param(QStringLiteral("ValidTgts")), QStringLiteral("Creature"));
    EXPECT_EQ(exile.param(QStringLiteral("Haunting")), QStringLiteral("True"));
}

TEST(T8HauntScript, TheKeywordAndItsExpansionAreSupported)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:Test\nManaCost:1 B\nTypes:Creature Spirit\nPT:2/2\n"
                                                "K:Haunt:TrigPing\nSVar:TrigPing:DB$ GainLife | Defined$ You | "
                                                "LifeAmount$ 2\n"));
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    ASSERT_FALSE(support.keywordLines.isEmpty());
    EXPECT_EQ(support.keywordLines.first().family, QStringLiteral("Haunt"));
    EXPECT_TRUE(support.keywordLines.first().parsed) << support.keywordLines.first().reasons.join(",").toStdString();
    ASSERT_FALSE(support.abilities.isEmpty());
    for (const rules::AbilitySupport &ability : support.abilities) {
        EXPECT_TRUE(ability.supported) << ability.source.toStdString() << ": "
                                       << ability.reasons.join(",").toStdString();
    }
}

TEST(T8HauntScript, ASpellHauntAndAMissingSVarStayManual)
{
    const rules::CardScript spell =
        rules::CardScript::parse(QStringLiteral("Name:Test\nManaCost:1 B\nTypes:Sorcery\nK:Haunt:TrigPing\n"
                                                "SVar:TrigPing:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"));
    EXPECT_TRUE(spell.faces[0].triggers.isEmpty()) << "a spell's Haunt needs a graveyard-after-resolving trigger";
    const rules::FaceSupport spellSupport = rules::checkSupport(spell.faces[0]);
    ASSERT_FALSE(spellSupport.keywordLines.isEmpty());
    EXPECT_TRUE(spellSupport.keywordLines.first().reasons.contains(QStringLiteral("keyword:Haunt.spell")))
        << spellSupport.keywordLines.first().reasons.join(",").toStdString();

    const rules::CardScript missing =
        rules::CardScript::parse(QStringLiteral("Name:Test\nManaCost:1 B\nTypes:Creature Spirit\nPT:2/2\n"
                                                "K:Haunt:Missing\n"));
    EXPECT_TRUE(missing.faces[0].triggers.isEmpty());
    const rules::FaceSupport missingSupport = rules::checkSupport(missing.faces[0]);
    ASSERT_FALSE(missingSupport.keywordLines.isEmpty());
    EXPECT_TRUE(missingSupport.keywordLines.first().reasons.contains(QStringLiteral("keyword:Haunt.svar")))
        << missingSupport.keywordLines.first().reasons.join(",").toStdString();
}

TEST_F(HauntTest, EntersPingsThenHauntsAndTheHauntedCreaturesDeathPingsAgain)
{
    startGame();
    Server_Card *haunter = enter(players[0], QStringLiteral("Test Haunter"));
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"));
    ASSERT_TRUE(haunter && bear);
    const int life = players[0]->getLifeTotal();

    // Enters: the card's own SVar runs.
    Server_Card *entered = offerOn(players[0]);
    ASSERT_NE(entered, nullptr);
    GameEventStorage entryGes;
    ASSERT_EQ(resolve(players[0], entered, entryGes), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 2);

    // Dies: exile it haunting the bear.
    die(players[0], haunter);
    Server_Card *exileOffer = offerOn(players[0]);
    ASSERT_NE(exileOffer, nullptr);
    ASSERT_EQ(arrow(players[0], exileOffer, bear), Response::RespOk);
    GameEventStorage exileGes;
    ASSERT_EQ(resolve(players[0], exileOffer, exileGes), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().first()->getName(), QStringLiteral("Test Haunter"));
    const auto links = hauntLinks(game);
    ASSERT_EQ(links.size(), 1);
    EXPECT_EQ(links.first().first, bear->getId());
    EXPECT_EQ(links.first().second, zone(players[0], ZoneNames::EXILE)->getCards().first());

    // The haunted creature dies: the exiled card's trigger runs the same SVar again.
    const int before = players[0]->getLifeTotal();
    die(players[1], bear);
    EXPECT_TRUE(hauntLinks(game).isEmpty()) << "the link ends with the haunted creature";
    Server_Card *hauntOffer = offerOn(players[0]);
    ASSERT_NE(hauntOffer, nullptr);
    GameEventStorage hauntGes;
    ASSERT_EQ(resolve(players[0], hauntOffer, hauntGes), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), before + 2);
}

TEST_F(HauntTest, UndoOfTheExilePutsTheCardBackAndDropsTheLink)
{
    startGame();
    Server_Card *haunter = enter(players[0], QStringLiteral("Test Haunter"));
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"));
    ASSERT_TRUE(haunter && bear);
    Server_Card *entered = offerOn(players[0]);
    ASSERT_NE(entered, nullptr);
    GameEventStorage entryGes;
    ASSERT_EQ(resolve(players[0], entered, entryGes), Response::RespOk);

    die(players[0], haunter);
    Server_Card *exileOffer = offerOn(players[0]);
    ASSERT_NE(exileOffer, nullptr);
    ASSERT_EQ(arrow(players[0], exileOffer, bear), Response::RespOk);
    GameEventStorage exileGes;
    ASSERT_EQ(resolve(players[0], exileOffer, exileGes), Response::RespOk);
    ASSERT_EQ(hauntLinks(game).size(), 1);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());
    EXPECT_TRUE(hauntLinks(game).isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCard(haunter->getId()), haunter);
}

/// #4247: the haunt link is removed when the haunted creature dies; undoing that death puts the link back, so the
/// haunted creature dying again still triggers the exiled card.
TEST_F(HauntTest, UndoOfTheHauntedCreaturesDeathKeepsTheHauntLink)
{
    startGame();
    Server_Card *haunter = enter(players[0], QStringLiteral("Test Haunter"));
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"));
    ASSERT_TRUE(haunter && bear);
    Server_Card *entered = offerOn(players[0]);
    ASSERT_NE(entered, nullptr);
    GameEventStorage entryGes;
    ASSERT_EQ(resolve(players[0], entered, entryGes), Response::RespOk);

    die(players[0], haunter);
    Server_Card *exileOffer = offerOn(players[0]);
    ASSERT_NE(exileOffer, nullptr);
    ASSERT_EQ(arrow(players[0], exileOffer, bear), Response::RespOk);
    GameEventStorage exileGes;
    ASSERT_EQ(resolve(players[0], exileOffer, exileGes), Response::RespOk);
    ASSERT_EQ(hauntLinks(game).size(), 1);

    die(players[1], bear);
    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(bear->getId()), bear);
    ASSERT_EQ(hauntLinks(game).size(), 1);

    die(players[1], bear);
    Server_Card *hauntOffer = offerOn(players[0]);
    ASSERT_NE(hauntOffer, nullptr) << "the restored link must fire when the haunted creature dies again";
    const int before = players[0]->getLifeTotal();
    GameEventStorage hauntGes;
    ASSERT_EQ(resolve(players[0], hauntOffer, hauntGes), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), before + 2);
}

TEST_F(HauntTest, WithNoCreatureToHauntTheCardStaysInTheGraveyard)
{
    startGame();
    Server_Card *haunter = enter(players[0], QStringLiteral("Test Haunter"));
    ASSERT_NE(haunter, nullptr);
    Server_Card *entered = offerOn(players[0]);
    ASSERT_NE(entered, nullptr);
    GameEventStorage entryGes;
    ASSERT_EQ(resolve(players[0], entered, entryGes), Response::RespOk);

    die(players[0], haunter);
    if (Server_Card *exileOffer = offerOn(players[0])) {
        GameEventStorage exileGes;
        EXPECT_EQ(resolve(players[0], exileOffer, exileGes), Response::RespOk);
    }
    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());
    EXPECT_TRUE(hauntLinks(game).isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCard(haunter->getId()), haunter);
}

TEST_F(HauntTest, TheHauntedCreatureDyingToLethalDamageStillTriggersTheHauntingCard)
{
    startGame();
    Server_Card *haunter = enter(players[0], QStringLiteral("Test Haunter"));
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"));
    ASSERT_TRUE(haunter && bear);
    Server_Card *entered = offerOn(players[0]);
    ASSERT_NE(entered, nullptr);
    GameEventStorage entryGes;
    ASSERT_EQ(resolve(players[0], entered, entryGes), Response::RespOk);

    die(players[0], haunter);
    Server_Card *exileOffer = offerOn(players[0]);
    ASSERT_NE(exileOffer, nullptr);
    ASSERT_EQ(arrow(players[0], exileOffer, bear), Response::RespOk);
    GameEventStorage exileGes;
    ASSERT_EQ(resolve(players[0], exileOffer, exileGes), Response::RespOk);
    ASSERT_EQ(hauntLinks(game).size(), 1);

    // Lethal damage (1 marked, then a -1/-1 counter): the state-based action moves the bear after the command, then
    // recomputes statics before it offers the dies triggers. The haunt link must survive that and fire the exiled card.
    const int before = players[0]->getLifeTotal();
    GameCommand damage;
    auto *attr = damage.MutableExtension(Command_SetCardAttr::ext);
    attr->set_zone(ZoneNames::TABLE);
    attr->set_card_id(bear->getId());
    attr->set_attribute(AttrDamage);
    attr->set_attr_value("1");
    ResponseContainer damageRc(0);
    GameEventStorage damageGes;
    ASSERT_EQ(players[1]->processGameCommand(damage, damageRc, damageGes), Response::RespOk);
    GameCommand shrink;
    auto *counter = shrink.MutableExtension(Command_SetCardCounter::ext);
    counter->set_zone(ZoneNames::TABLE);
    counter->set_card_id(bear->getId());
    counter->set_counter_type("-1/-1");
    counter->set_counter_value(1);
    GameEventStorage shrinkGes;
    ASSERT_EQ(players[1]->processGameCommand(shrink, damageRc, shrinkGes), Response::RespOk);
    ASSERT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 0) << "the bear died to damage";
    Server_Card *hauntOffer = offerOn(players[0]);
    ASSERT_NE(hauntOffer, nullptr) << "the haunted creature's death must trigger the exiled card";
    GameEventStorage hauntGes;
    ASSERT_EQ(resolve(players[0], hauntOffer, hauntGes), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), before + 2);
    EXPECT_TRUE(hauntLinks(game).isEmpty());
}
