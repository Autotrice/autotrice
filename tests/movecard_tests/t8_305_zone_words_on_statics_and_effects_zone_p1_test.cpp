/** @file t8_305_zone_words_on_statics_and_effects_zone_p1_test.cpp
 *  @brief t8-305 (part 1): ChangeZone origin/destination lists. A hand pick into a graveyard moves one card from the
 *         caster's hand and the undo puts it back. Made-up scripts.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_move_card_struct.h"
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The server code links against one shared RNG handle (the deck is shuffled when the game starts).
RNG_Abstract *rng = nullptr;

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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"grave_pick", "Name:Test Grave Pick\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Hand | "
                   "Destination$ Graveyard | ChangeType$ Card | ChangeNum$ 1 | Mandatory$ True\n"},
    {"sirens_ruse", "Name:Test Sirens Ruse\nManaCost:1 U\nTypes:Instant\nA:SP$ ChangeZone | ValidTgts$ "
                    "Creature.YouCtrl | Origin$ Battlefield | Destination$ Exile | RememberLKI$ True | Imprint$ True "
                    "| SubAbility$ DBReturn\nSVar:DBReturn:DB$ ChangeZone | Defined$ Imprinted | Origin$ All | "
                    "Destination$ Battlefield\n"},
    {"commit", "Name:Test Commit\nManaCost:3 U\nTypes:Instant\nA:SP$ ChangeZone | TgtZone$ Stack,Battlefield | "
               "Origin$ Battlefield,Stack | Destination$ Library | ValidTgts$ Permanent.nonLand,Card.inZoneStack | "
               "LibraryPosition$ 1\n"},
    {"returner", "Name:Test Returner\nManaCost:1\nTypes:Creature\nPT:1/1\n"
                 "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | TriggerZones$ Battlefield | "
                 "ValidCard$ Card.Self | Execute$ TrigReturn\n"
                 "SVar:TrigReturn:DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | Origin$ All | Destination$ "
                 "Battlefield\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Grave Pick", "main");
    deck.addCard("Test Sirens Ruse", "main");
    deck.addCard("Test Commit", "main");
    deck.addCard("Test Returner", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8_305ZoneWordsP1ServerTest : public ::testing::Test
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
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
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

    static int count(Server_Player *player, const char *zoneName, const QString &cardName = {})
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += cardName.isEmpty() || card->getName() == cardName ? 1 : 0;
        }
        return n;
    }

    /// Puts @p name onto the battlefield, has it die and returns the offered dies trigger.
    Server_Card *die(const QString &name)
    {
        Server_Card *card = put(players[0], name, ZoneNames::TABLE);
        if (!card) {
            return nullptr;
        }
        CommandContainer container;
        container.set_game_id(1);
        Command_MoveCard *cmd = container.add_game_command()->MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::GRAVE);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->processGameCommand(container.game_command(0), rc, ges), Response::RespOk);
        ges.sendToGame(game);
        for (Server_Card *offer : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (offer->isOfferedTrigger()) {
                return offer;
            }
        }
        ADD_FAILURE() << "no dies trigger offered";
        return nullptr;
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

int inZone(Server_Player *p, const char *z, const QString &name)
{
    int n = 0;
    for (Server_Card *c : p->getZones().value(z)->getCards()) {
        n += c->getName() == name;
    }
    return n;
}

QString notices(const GameEventStorage &ges)
{
    QStringList out;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
            out.append(QStringLiteral("%1: %2 %3")
                           .arg(notice.notice_type())
                           .arg(QString::fromStdString(notice.card_name()))
                           .arg(QString::fromStdString(notice.reason())));
        }
    }
    return out.join(QStringLiteral("\n"));
}

QString gaps(const Server_Game *game)
{
    QStringList out;
    for (const gaplog::GapRecord &record : game->gapRecorder().snapshot().gaps) {
        out.append(record.code + QStringLiteral(": ") + record.detail);
    }
    return out.join(QStringLiteral("\n"));
}

TEST_F(T8_305ZoneWordsP1ServerTest, HandPickIntoGraveyardMovesOneCardAndUndoPutsItBack)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::HAND);
    put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Grave Pick", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the caster picks a card from their hand";
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    const auto &options = game->getPendingResolve()->spec.options;
    ASSERT_EQ(options.size(), 2);
    Command_PromptResponse pick;
    pick.set_prompt_id(game->getPendingResolve()->promptId);
    pick.add_option(0);
    ResponseContainer rc(0);
    GameEventStorage picked;
    ASSERT_EQ(players[0]->cmdPromptResponse(pick, rc, picked), Response::RespOk);
    EXPECT_EQ(inZone(players[0], ZoneNames::GRAVE, "Test Bear") + inZone(players[0], ZoneNames::GRAVE, "Forest"), 1);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(inZone(players[0], ZoneNames::GRAVE, "Test Bear") + inZone(players[0], ZoneNames::GRAVE, "Forest"), 0);
}

TEST_F(T8_305ZoneWordsP1ServerTest, ImprintedCardReturnsFromAnyZoneAndUndoRestores)
{
    // Siren's Ruse: exile a creature you control imprinted, then return the imprinted card from wherever it is.
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    Server_Card *ruse = put(players[0], "Test Sirens Ruse", ZoneNames::STACK);
    ASSERT_NE(ruse, nullptr);
    ASSERT_EQ(arrow(players[0], ruse, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ruse, ges), Response::RespOk) << notices(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1) << "it came back";
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Bear"), 0);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(T8_305ZoneWordsP1ServerTest, TargetedSpellGoesIntoLibrarySecondFromTopAndUndoRestores)
{
    // Commit: target spell or nonland permanent into its owner's library second from the top (LibraryPosition$ 1).
    startGame();
    Server_Card *victim = put(players[1], "Test Bear", ZoneNames::STACK);
    ASSERT_NE(victim, nullptr);
    Server_Card *commit = put(players[0], "Test Commit", ZoneNames::STACK);
    ASSERT_NE(commit, nullptr);
    ASSERT_EQ(arrow(players[0], commit, victim), Response::RespOk);
    const int deckBefore = count(players[1], ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], commit, ges), Response::RespOk) << notices(ges).toStdString() << "\n"
                                                                  << gaps(game).toStdString();
    ASSERT_EQ(count(players[1], ZoneNames::DECK), deckBefore + 1);
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().at(1)->getName(), "Test Bear") << "second from the top";
    EXPECT_EQ(count(players[1], ZoneNames::STACK, "Test Bear"), 0);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), deckBefore);
    EXPECT_EQ(count(players[1], ZoneNames::STACK, "Test Bear"), 1);
}

TEST_F(T8_305ZoneWordsP1ServerTest, TriggeredCardReturnsFromAnyZone)
{
    // Edea, Possessed Sorceress: the card that died comes back from wherever the trigger left it (`Origin$ All`).
    startGame();
    Server_Card *offer = die("Test Returner");
    ASSERT_NE(offer, nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Returner"), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << notices(ges).toStdString() << "\n"
                                                                 << gaps(game).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Returner"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Returner"), 0);
}

} // namespace
