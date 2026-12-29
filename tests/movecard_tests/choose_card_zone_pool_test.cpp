/** @file choose_card_zone_pool_test.cpp
 *  @brief Q3b1: ChooseCard from the chooser's library or graveyard (37 cards).
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ogre", "Name:Test Ogre\nManaCost:2 R\nTypes:Creature Ogre\nPT:3/3\n"},
    // the caster picks a creature card of their own graveyard; it is exiled
    {"gravepick", "Name:Test Gravepick\nManaCost:B\nTypes:Sorcery\n"
                  "A:SP$ ChooseCard | Defined$ You | Choices$ Creature.YouOwn | ChoiceZone$ Graveyard | "
                  "Mandatory$ True | RememberChosen$ True | SubAbility$ DBExile\n"
                  "SVar:DBExile:DB$ ChangeZoneAll | ChangeType$ Card.IsRemembered | Origin$ Graveyard | "
                  "Destination$ Exile\n"},
    // look at the top three cards, choose one of them from the library, put it into hand
    {"libpick", "Name:Test Libpick\nManaCost:U\nTypes:Sorcery\n"
                "A:SP$ PeekAndReveal | Defined$ You | PeekAmount$ 3 | NoReveal$ True | RememberPeeked$ True | "
                "SubAbility$ PickOne\n"
                "SVar:PickOne:DB$ ChooseCard | Defined$ You | Amount$ 1 | Choices$ Card.IsRemembered | "
                "Mandatory$ True | ChoiceZone$ Library | SubAbility$ DBHand\n"
                "SVar:DBHand:DB$ GainLife | LifeAmount$ 3\n"},
    // a random land card of the caster's own library goes to hand
    {"librand", "Name:Test Librand\nManaCost:G\nTypes:Sorcery\n"
                "A:SP$ ChooseCard | Choices$ Land.YouOwn | ChoiceZone$ Library | AtRandom$ True | Amount$ 1 | "
                "SubAbility$ DBHand\n"
                "SVar:DBHand:DB$ GainLife | LifeAmount$ 3\n"},
    // another player's library stays manual
    {"oppthief", "Name:Test Oppthief\nManaCost:B\nTypes:Sorcery\n"
                 "A:SP$ ChooseCard | Choices$ Creature.OppOwn | ChoiceZone$ Library | Mandatory$ True | "
                 "SubAbility$ DBHand\n"
                 "SVar:DBHand:DB$ GainLife | LifeAmount$ 3\n"},
    // one pool spanning two zones: the caster's hand and graveyard
    {"multipick", "Name:Test Multipick\nManaCost:B\nTypes:Sorcery\n"
                  "A:SP$ ChooseCard | Choices$ Card.YouOwn | ChoiceZone$ Hand,Graveyard | MinAmount$ 0 | "
                  "SubAbility$ DBGain\n"
                  "SVar:DBGain:DB$ GainLife | LifeAmount$ 1\n"},
    // a random pick from the hand and the library: the library must not replace the hand part of the pool
    {"handlib", "Name:Test HandLib\nManaCost:B\nTypes:Sorcery\n"
                "A:SP$ ChooseCard | Choices$ Card.YouOwn | ChoiceZone$ Hand,Library | AtRandom$ True | "
                "Mandatory$ True | RememberChosen$ True | SubAbility$ DBExile\n"
                "SVar:DBExile:DB$ ChangeZoneAll | ChangeType$ Card.IsRemembered | Origin$ Library | "
                "Destination$ Exile | SubAbility$ DBGain\n"
                "SVar:DBGain:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Gravepick", "Test Libpick", "Test Librand", "Test Oppthief", "Test Multipick",
                             "Test HandLib"}) {
        deck.addCard(name, "main");
    }
    for (const char *name : {"Test Bear", "Test Ogre"}) {
        for (int i = 0; i < 6; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 14; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChooseCardZonePoolTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

/// The prompt request the responder gets (with options), or the stripped copy the others get.
Event_PromptRequest requestOf(const GameEventStorage &ges, bool others = false)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) == others) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

/// Why the resolve was refused, or an empty string.
QString refusalOf(const GameEventStorage &ges)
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

QStringList namesIn(Server_Player *player, const char *name)
{
    QStringList out;
    for (const Server_Card *card : player->getZones().value(name)->getCards()) {
        out << card->getName();
    }
    out.sort();
    return out;
}

Response::ResponseCode answer(Server_Player *player, unsigned promptId, int option, GameEventStorage &ges)
{
    Command_PromptResponse cmd;
    cmd.set_prompt_id(promptId);
    if (option >= 0) {
        cmd.add_option(option);
    }
    ResponseContainer rc(0);
    return player->cmdPromptResponse(cmd, rc, ges);
}

#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

TEST_F(ChooseCardZonePoolTest, CasterPicksFromTheirOwnGraveyardOnly)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Bear", ZoneNames::GRAVE);
    put(p, "Test Ogre", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    CAST(spell, "Test Gravepick", p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_TRUE(ask.has_prompt()) << "the graveyard pick is asked, not refused";
    ASSERT_EQ(ask.prompt().options_size(), 2) << "the opponent's creature is not on offer (YouOwn)";
    EXPECT_EQ(ask.prompt().responder_player_id(), p->getPlayerId());
    GameEventStorage done;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), 1, done), Response::RespOk)
        << "error: " << refusalOf(done).toStdString();
    EXPECT_EQ(namesIn(p, ZoneNames::EXILE), QStringList{ask.prompt().options(1).label().c_str()});
    EXPECT_EQ(namesIn(p, ZoneNames::GRAVE).size(), 2) << "the other creature and the resolved spell";
    EXPECT_EQ(namesIn(players[1], ZoneNames::GRAVE), QStringList{"Test Bear"});
}

TEST_F(ChooseCardZonePoolTest, GraveyardPickIsUndoneAsOneUnit)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Bear", ZoneNames::GRAVE);
    put(p, "Test Ogre", ZoneNames::GRAVE);
    CAST(spell, "Test Gravepick", p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_TRUE(ask.has_prompt());
    GameEventStorage done;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), 0, done), Response::RespOk);
    ASSERT_EQ(namesIn(p, ZoneNames::EXILE).size(), 1);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(p, undone), Response::RespOk);
    EXPECT_TRUE(namesIn(p, ZoneNames::EXILE).isEmpty());
    EXPECT_EQ(namesIn(p, ZoneNames::GRAVE), (QStringList{"Test Bear", "Test Ogre"}));
}

TEST_F(ChooseCardZonePoolTest, LoneGraveyardCandidateIsTakenWithoutAsking)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Ogre", ZoneNames::GRAVE);
    CAST(spell, "Test Gravepick", p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_FALSE(requestOf(ges).has_prompt());
    EXPECT_EQ(namesIn(p, ZoneNames::EXILE), QStringList{"Test Ogre"});
}

TEST_F(ChooseCardZonePoolTest, AZoneListOffersTheCardsOfEveryZone)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Bear", ZoneNames::GRAVE);
    put(p, "Test Ogre", ZoneNames::HAND);
    QStringList expected;
    for (const Server_Card *card : zone(p, ZoneNames::HAND)->getCards()) {
        expected << card->getName();
    }
    CAST(spell, "Test Multipick", p);
    expected.removeAll(QStringLiteral("Test Multipick"));
    expected << QStringLiteral("Test Bear");
    expected.sort();
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << "refusal: " << refusalOf(ges).toStdString();
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_TRUE(ask.has_prompt()) << "the hand/graveyard pick is asked, not refused";
    QStringList offered;
    for (const auto &option : ask.prompt().options()) {
        offered << QString::fromStdString(option.label());
    }
    offered.sort();
    EXPECT_EQ(offered, expected) << "the caster's hand and graveyard are both on offer";
}

TEST_F(ChooseCardZonePoolTest, ALibraryZoneAppendsToTheEarlierZonesOfTheList)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Ogre", ZoneNames::HAND);
    const QStringList handBefore = namesIn(p, ZoneNames::HAND);
    ASSERT_FALSE(handBefore.isEmpty());
    CAST(spell, "Test HandLib", p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << "refusal: " << refusalOf(ges).toStdString();
    // The random pick keeps the pool's order (the quiet RNG ties every card): the hand comes first, so the pick
    // is a hand card and the library sweep that follows finds nothing.
    EXPECT_TRUE(namesIn(p, ZoneNames::EXILE).isEmpty())
        << "the pick came from the library, so the hand part of the pool was lost";
    EXPECT_EQ(namesIn(p, ZoneNames::HAND), handBefore) << "the hand part of the pool is kept";
}

TEST_F(ChooseCardZonePoolTest, LibraryPickIsShownToTheChooserOnly)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Libpick", p);
    Server_CardZone *deck = zone(p, ZoneNames::DECK);
    ASSERT_GE(deck->getCards().size(), 4);
    QStringList top;
    for (int i = 0; i < 3; ++i) {
        top << deck->getCards()[i]->getName();
    }
    const int libraryBefore = deck->getCards().size();
    const int lifeBefore = p->getLifeTotal();
    const QStringList handBefore = namesIn(p, ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const Event_PromptRequest peek = requestOf(ges);
    ASSERT_TRUE(peek.has_prompt());
    GameEventStorage looked;
    ASSERT_EQ(answer(p, peek.prompt().prompt_id(), -1, looked), Response::RespOk);
    const Event_PromptRequest ask = requestOf(looked);
    ASSERT_TRUE(ask.has_prompt()) << "the library choice is asked, not refused";
    ASSERT_EQ(ask.prompt().options_size(), 3) << "only the cards the peek remembered are offered";
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(QString::fromStdString(ask.prompt().options(i).label()), top[i]);
    }
    EXPECT_EQ(ask.prompt().responder_player_id(), p->getPlayerId());
    // the others get neither the names nor how many cards match (#3162)
    const Event_PromptRequest seen = requestOf(looked, true);
    ASSERT_TRUE(seen.has_prompt());
    EXPECT_EQ(seen.prompt().options_size(), 0);
    EXPECT_FALSE(seen.prompt().has_total());
    GameEventStorage done;
    const auto code = answer(p, ask.prompt().prompt_id(), 1, done);
    ASSERT_EQ(code, Response::RespOk) << "code " << int(code) << " error: " << refusalOf(done).toStdString();
    // choosing moves nothing; the follow-up link ran, so the pick was accepted
    EXPECT_EQ(zone(p, ZoneNames::DECK)->getCards().size(), libraryBefore);
    EXPECT_EQ(namesIn(p, ZoneNames::HAND), handBefore);
    EXPECT_EQ(p->getLifeTotal(), lifeBefore + 3);
}

TEST_F(ChooseCardZonePoolTest, LibraryPickIsUndoneAsOneUnit)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Libpick", p);
    const int libraryBefore = zone(p, ZoneNames::DECK)->getCards().size();
    const int lifeBefore = p->getLifeTotal();
    const QStringList handBefore = namesIn(p, ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const Event_PromptRequest peek = requestOf(ges);
    ASSERT_TRUE(peek.has_prompt());
    GameEventStorage looked;
    ASSERT_EQ(answer(p, peek.prompt().prompt_id(), -1, looked), Response::RespOk);
    const Event_PromptRequest ask = requestOf(looked);
    ASSERT_TRUE(ask.has_prompt());
    GameEventStorage done;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), 2, done), Response::RespOk)
        << "error: " << refusalOf(done).toStdString();
    ASSERT_EQ(p->getLifeTotal(), lifeBefore + 3);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(p, undone), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::DECK)->getCards().size(), libraryBefore);
    EXPECT_EQ(namesIn(p, ZoneNames::HAND), handBefore);
    EXPECT_EQ(p->getLifeTotal(), lifeBefore);
}

TEST_F(ChooseCardZonePoolTest, RandomLibraryPickTakesACardOfTheirOwnWithoutAsking)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Librand", p);
    int forests = 0;
    for (const Server_Card *card : zone(p, ZoneNames::DECK)->getCards()) {
        forests += card->getName() == QStringLiteral("Forest");
    }
    ASSERT_GT(forests, 0);
    const int opponentLibrary = zone(players[1], ZoneNames::DECK)->getCards().size();
    const int lifeBefore = p->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << "error: " << refusalOf(ges).toStdString();
    EXPECT_FALSE(requestOf(ges).has_prompt());
    EXPECT_EQ(p->getLifeTotal(), lifeBefore + 3) << "the random library pick resolved without a question";
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().size(), opponentLibrary);
}

TEST_F(ChooseCardZonePoolTest, AnotherPlayersLibraryStaysManual)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Oppthief", p);
    const int opponentLibrary = zone(players[1], ZoneNames::DECK)->getCards().size();
    const int handBefore = zone(p, ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    resolve(p, spell, ges);
    EXPECT_FALSE(requestOf(ges).has_prompt());
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().size(), opponentLibrary);
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), handBefore);
}

TEST_F(ChooseCardZonePoolTest, AutomationOffLeavesTheLibraryAlone)
{
    startGame(false, false);
    Server_Player *p = players[0];
    CAST(spell, "Test Libpick", p);
    const int libraryBefore = zone(p, ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    resolve(p, spell, ges);
    EXPECT_FALSE(requestOf(ges).has_prompt());
    EXPECT_EQ(zone(p, ZoneNames::DECK)->getCards().size(), libraryBefore);
}

} // namespace
