/** @file t8_614a_remove_all_abilities_graveyard_test.cpp
 *  @brief t8-614a: `AffectedZone$ Graveyard | RemoveAllAbilities$ True` (Yixlid Jailer) strips cards in graveyards of
 *         their abilities, on the board and only while the card stays there. Made-up scripts.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_lost_abilities.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\nK:Flying\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"jailer", "Name:Test Jailer\nManaCost:2 B\nTypes:Creature Human Wizard\nPT:2/2\n"
               "S:Mode$ Continuous | Affected$ Card | AffectedZone$ Graveyard | RemoveAllAbilities$ True\n"},
    {"flasher", "Name:Test Flasher\nManaCost:1 R\nTypes:Sorcery\nK:Flashback:2 R\n"
                "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 1\n"},
    {"dier", "Name:Test Dier\nManaCost:1 B\nTypes:Creature Zombie\nPT:1/1\n"
             "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
             "Execute$ TrigLife | TriggerDescription$ When CARDNAME dies, you gain 1 life.\n"
             "SVar:TrigLife:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"unearther", "Name:Test Unearther\nManaCost:1 B\nTypes:Creature Zombie\nPT:1/1\nK:Unearth:1 B\n"},
    {"granter", "Name:Test Granter\nManaCost:1 B\nTypes:Creature Human\nPT:1/1\n"
                "S:Mode$ Continuous | Affected$ Creature.YouOwn | AffectedZone$ Graveyard | AddKeyword$ Unearth:B\n"},
    {"gwatch", "Name:Test Watcher\nManaCost:1 B\nTypes:Creature Zombie\nPT:1/1\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature | "
               "TriggerZones$ Graveyard | Execute$ TrigLife | TriggerDescription$ Graveyard watcher.\n"
               "SVar:TrigLife:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Jailer", "main");
        deck.addCard("Test Flasher", "main");
        deck.addCard("Test Dier", "main");
        deck.addCard("Test Unearther", "main");
        deck.addCard("Test Watcher", "main");
        deck.addCard("Test Granter", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class JailerTest : public ::testing::Test
{
protected:
    LowestRng testRng;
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || from == to) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// A client's Command_MoveCard of @p card from @p from to the same player's @p to.
    Response::ResponseCode
    moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to, int faceDown = -1)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        CardToMove *item = cmd->mutable_cards_to_move()->add_card();
        item->set_card_id(card->getId());
        if (faceDown >= 0) {
            item->set_face_down(faceDown != 0);
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Draws @p name into @p player's hand and casts it.
    Response::ResponseCode cast(Server_Player *player, const QString &name, int faceDown = -1)
    {
        Server_Card *card = place(player, name, ZoneNames::HAND);
        return card ? moveCmd(player, card, ZoneNames::HAND, ZoneNames::STACK, faceDown) : Response::RespNameNotFound;
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    int noticeCount(Event_GameLogNotice::NoticeType type) const
    {
        return int(uis[0]->notices.count(int(type)));
    }

    static constexpr int kDeclareAttackers = 5;

    Server_Card *toGrave(Server_Player *player, const QString &name)
    {
        Server_Card *card = place(player, name, ZoneNames::TABLE);
        EXPECT_EQ(moveCmd(player, card, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
        return card;
    }
};

} // namespace

TEST(T8614aParseTest, JailerLineHasNoVetoReason)
{
    const QString text =
        QStringLiteral("Name:Test Jailer\nManaCost:2 B\nTypes:Creature Human Wizard\nPT:2/2\n"
                       "S:Mode$ Continuous | Affected$ Card | AffectedZone$ Graveyard | RemoveAllAbilities$ True\n");
    const auto veto = rules::checkSupport(rules::CardScript::parse(text).faces[0]).vetoReasons;
    EXPECT_TRUE(veto.isEmpty()) << veto.join(',').toStdString();
}

TEST_F(JailerTest, GraveyardCardsOfBothPlayersLoseTheirAbilitiesWhileTheJailerStays)
{
    startGame();
    Server_Card *jailer = place(players[0], "Test Jailer", ZoneNames::TABLE);
    Server_Card *mine = toGrave(players[0], "Test Flasher");
    Server_Card *theirs = toGrave(players[1], "Test Flasher");
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    EXPECT_EQ(abilityLossOf(game, server.library, mine).kind, AbilityLossKind::Lost);
    EXPECT_TRUE(serverrules::faceOf(server.library, mine)->keywords.isEmpty());
    EXPECT_TRUE(serverrules::faceOf(server.library, theirs)->keywords.isEmpty());
    EXPECT_FALSE(serverrules::faceOf(server.library, bear)->keywords.isEmpty()) << "the battlefield is untouched";
    ASSERT_EQ(moveCmd(players[0], jailer, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_FALSE(serverrules::faceOf(server.library, mine)->keywords.isEmpty()) << "Jailer left: flashback is back";
    EXPECT_FALSE(serverrules::faceOf(server.library, theirs)->keywords.isEmpty());
}

TEST_F(JailerTest, ACardThatLeavesTheGraveyardGetsItsAbilitiesBackAndAGraveyardJailerRemovesNothing)
{
    startGame();
    Server_Card *grave = toGrave(players[0], "Test Flasher");
    ASSERT_NE(grave, nullptr);
    toGrave(players[1], "Test Jailer"); // hosts no static in a graveyard
    EXPECT_FALSE(serverrules::faceOf(server.library, grave)->keywords.isEmpty());
    place(players[0], "Test Jailer", ZoneNames::TABLE);
    EXPECT_TRUE(serverrules::faceOf(server.library, grave)->keywords.isEmpty());
    ASSERT_EQ(moveCmd(players[0], grave, ZoneNames::GRAVE, ZoneNames::HAND), Response::RespOk);
    EXPECT_FALSE(serverrules::faceOf(server.library, grave)->keywords.isEmpty()) << "in hand it is a normal card";
}

TEST_F(JailerTest, ADiesTriggerStillOffersWithTheJailerOut)
{
    startGame();
    place(players[0], "Test Jailer", ZoneNames::TABLE);
    Server_Card *dier = place(players[0], "Test Dier", ZoneNames::TABLE);
    ASSERT_EQ(moveCmd(players[0], dier, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "CR 603.10a: it looks back at the battlefield";
}

TEST_F(JailerTest, AGraveyardTriggerDoesNotOfferWhileTheJailerStays)
{
    startGame();
    Server_Card *jailer = place(players[0], "Test Jailer", ZoneNames::TABLE);
    toGrave(players[0], "Test Watcher");
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 0) << "no abilities in the graveyard, so no trigger from there";
    ASSERT_EQ(moveCmd(players[0], jailer, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    Server_Card *bear2 = place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], bear2, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "Jailer gone: the graveyard trigger works";
}

TEST_F(JailerTest, UnearthIsRefusedFromTheGraveyardWhileTheJailerStays)
{
    startGame();
    place(players[0], "Test Jailer", ZoneNames::TABLE);
    Server_Card *card = toGrave(players[0], "Test Unearther");
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
    cmd->set_card_id(card->getId());
    cmd->set_zone(ZoneNames::GRAVE);
    cmd->set_unearth(true);
    cmd->set_pay_cost(false);
    GameEventStorage ges;
    EXPECT_NE(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCard(card->getId()), card) << "it stays in the graveyard";
}

TEST_F(JailerTest, AnUnearthGrantedAfterTheJailerIsRunAndOneGrantedBeforeItIsRefused)
{
    startGame();
    auto unearth = [&](Server_Card *card) {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_zone(ZoneNames::GRAVE);
        cmd->set_unearth(true);
        cmd->set_pay_cost(false);
        GameEventStorage ges;
        return players[0]->processGameCommand(command, rc, ges);
    };
    // CR 613.7: the later timestamp wins, so a grant made after the Jailer entered survives its removal.
    place(players[0], "Test Jailer", ZoneNames::TABLE);
    place(players[0], "Test Granter", ZoneNames::TABLE);
    Server_Card *later = toGrave(players[0], "Test Bear");
    EXPECT_EQ(unearth(later), Response::RespOk) << "granted after the removal: the Unearth stays";
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(later->getId()), later) << "it left the graveyard";
}

TEST_F(JailerTest, AnUnearthGrantedBeforeTheJailerIsLost)
{
    startGame();
    place(players[0], "Test Granter", ZoneNames::TABLE);
    place(players[0], "Test Jailer", ZoneNames::TABLE);
    Server_Card *bear = toGrave(players[0], "Test Bear");
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
    cmd->set_card_id(bear->getId());
    cmd->set_zone(ZoneNames::GRAVE);
    cmd->set_unearth(true);
    cmd->set_pay_cost(false);
    GameEventStorage ges;
    EXPECT_NE(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCard(bear->getId()), bear);
}

TEST_F(JailerTest, ASpellCastFromTheGraveyardHasNoPrintedFlashbackUnderTheJailer)
{
    startGame();
    Server_Card *flasher = toGrave(players[0], "Test Flasher");
    EXPECT_EQ(abilityLossInGraveyardOf(game, server.library, flasher).kind, AbilityLossKind::None);
    place(players[0], "Test Jailer", ZoneNames::TABLE);
    EXPECT_EQ(abilityLossInGraveyardOf(game, server.library, flasher).kind, AbilityLossKind::Lost);
    flasher->setCastInfo(ZoneNames::GRAVE, 0);
    ASSERT_EQ(moveCmd(players[0], flasher, ZoneNames::GRAVE, ZoneNames::STACK), Response::RespOk);
    flasher->setCastInfo(ZoneNames::GRAVE, 0);
    EXPECT_EQ(abilityLossInGraveyardOf(game, server.library, flasher).kind, AbilityLossKind::Lost)
        << "the spell is still judged as the graveyard card it was cast from";
}
