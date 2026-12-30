/** @file t8_1047_repeat_each_types_resolver_test.cpp
 *  @brief t8-1047: RepeatEach over card types: the resolver runs one pass per distinct type (Atraxa, Grand Unifier + 3)
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"plains", "Name:Test Plains\nTypes:Basic Land Plains\n"},
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Artifact Creature Golem\nPT:3/3\n"},
    {"relica", "Name:Test Relic A\nManaCost:2\nTypes:Artifact\n"},
    {"relicb", "Name:Test Relic B\nManaCost:3\nTypes:Artifact\n"},
    // reveal the top four, for each card type pick one of that type into hand, the rest to the bottom
    {"sift", "Name:Test Sift\nManaCost:U\nTypes:Sorcery\n"
             "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ DBPeek\n"
             "SVar:DBPeek:DB$ PeekAndReveal | PeekAmount$ 4 | ImprintRevealed$ True | SubAbility$ DBRepeatTypes\n"
             "SVar:DBRepeatTypes:DB$ RepeatEach | RepeatTypesFrom$ ValidLibrary Card.IsImprinted | "
             "RepeatSubAbility$ ChooseCard | SubAbility$ DBChangeZone\n"
             "SVar:ChooseCard:DB$ ChooseCard | Choices$ Card.ChosenType+YouOwn+IsImprinted | ChoiceZone$ Library | "
             "RememberChosen$ True\n"
             "SVar:DBChangeZone:DB$ ChangeZone | Origin$ Library | Destination$ Hand | Defined$ Remembered | "
             "SubAbility$ ShuffleRest\n"
             "SVar:ShuffleRest:DB$ ChangeZoneAll | Origin$ Library | Destination$ Library | LibraryPosition$ -1 | "
             "RandomOrder$ True | ChangeType$ Card.IsImprinted+!IsRemembered | SubAbility$ DBCleanup\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearImprinted$ True\n"},
    // a pool the resolver does not plan (the graveyard) stays manual
    {"gravetypes", "Name:Test Gravetypes\nManaCost:B\nTypes:Sorcery\n"
                   "A:SP$ RepeatEach | RepeatTypesFrom$ ValidGraveyard Card.YouOwn | RepeatSubAbility$ DBPick\n"
                   "SVar:DBPick:DB$ ChooseCard | Choices$ Card.ChosenType+YouOwn | ChoiceZone$ Graveyard | "
                   "RememberChosen$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Plains", "main");
    deck.addCard("Test Golem", "main");
    deck.addCard("Test Relic A", "main");
    deck.addCard("Test Relic B", "main");
    deck.addCard("Test Sift", "main");
    deck.addCard("Test Gravetypes", "main");
    return deck.writeToString_Native().toStdString();
}

class T81047RepeatEachTypesResolverTest : public ::testing::Test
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

    static QStringList names(Server_Player *player, const char *zoneName)
    {
        QStringList out;
        for (const Server_Card *c : zone(player, zoneName)->getCards()) {
            out << c->getName();
        }
        return out;
    }

    /// Puts the named cards on top of the library, the first name topmost.
    void stackLibrary(Server_Player *player, const QStringList &topFirst)
    {
        for (int i = int(topFirst.size()) - 1; i >= 0; --i) {
            put(player, topFirst[i], ZoneNames::HAND);
            put(player, topFirst[i], ZoneNames::DECK);
        }
    }

    static Response::ResponseCode answer(Server_Player *player, unsigned promptId, int option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        if (option >= 0) {
            cmd.add_option(option);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    static QString noticeText(const GameEventStorage &ges)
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

// The first question is the reveal's look; the resolve pauses before the types loop, so the picks come as open prompts.
TEST_F(T81047RepeatEachTypesResolverTest, OnePickPerTypeAndTheRestToTheBottom)
{
    startGame();
    Server_Player *p = players[0];
    stackLibrary(p, {"Test Bear", "Test Plains", "Test Relic A", "Test Relic B"});
    ASSERT_EQ(names(p, ZoneNames::DECK).mid(0, 4),
              (QStringList{"Test Bear", "Test Plains", "Test Relic A", "Test Relic B"}));
    Server_Card *spell = put(p, "Test Sift", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int deckBefore = int(zone(p, ZoneNames::DECK)->getCards().size());
    const QStringList handBefore = names(p, ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the look at the revealed cards is asked";
    GameEventStorage looked;
    ASSERT_EQ(answer(p, game->getPendingResolve()->promptId, -1, looked), Response::RespOk);
    // one question per type (creature, land, artifact), each a "you may" pick among the cards of that type
    QString picked;
    QList<int> offered;
    for (int guard = 0; game->getPendingResolve() && guard < 6; ++guard) {
        const PendingResolve *ask = game->getPendingResolve();
        offered.append(int(ask->spec.options.size()));
        const int index = ask->spec.options.size() == 2 ? 1 : 0;
        if (ask->spec.options.size() == 2) {
            picked = ask->spec.options.at(index).label;
        }
        GameEventStorage done;
        ASSERT_EQ(answer(p, ask->promptId, index, done), Response::RespOk);
    }
    EXPECT_EQ(offered, (QList<int>{1, 1, 2})) << "creature, land, then the two artifacts";
    ASSERT_FALSE(picked.isEmpty());
    const QString other = picked == "Test Relic A" ? "Test Relic B" : "Test Relic A";
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    QStringList handNow = names(p, ZoneNames::HAND);
    for (const QString &n : handBefore) {
        handNow.removeOne(n);
    }
    handNow.sort();
    QStringList want{"Test Bear", "Test Plains", picked};
    want.sort();
    EXPECT_EQ(handNow, want);
    EXPECT_EQ(int(zone(p, ZoneNames::DECK)->getCards().size()), deckBefore - 3);
    EXPECT_EQ(names(p, ZoneNames::DECK).last(), other) << "the unpicked artifact goes to the bottom";
}

TEST_F(T81047RepeatEachTypesResolverTest, UndoRestoresHandAndLibrary)
{
    startGame();
    Server_Player *p = players[0];
    stackLibrary(p, {"Test Bear", "Test Plains", "Test Relic A", "Test Relic B"});
    Server_Card *spell = put(p, "Test Sift", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QString deckBefore = names(p, ZoneNames::DECK).join(',');
    const QStringList handBefore = names(p, ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage looked;
    ASSERT_EQ(answer(p, game->getPendingResolve()->promptId, -1, looked), Response::RespOk);
    for (int guard = 0; game->getPendingResolve() && guard < 6; ++guard) {
        GameEventStorage done;
        ASSERT_EQ(answer(p, game->getPendingResolve()->promptId, 0, done), Response::RespOk);
    }
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_NE(names(p, ZoneNames::DECK).join(','), deckBefore);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(p, undone), Response::RespOk);
    EXPECT_EQ(names(p, ZoneNames::DECK).join(','), deckBefore);
    EXPECT_EQ(names(p, ZoneNames::HAND), handBefore);
}

// "For each card type, you MAY put a card of that type": a pick can be declined, and then the card goes to the bottom.
TEST_F(T81047RepeatEachTypesResolverTest, EachTypesPickCanBeDeclined)
{
    startGame();
    Server_Player *p = players[0];
    stackLibrary(p, {"Test Bear", "Test Plains", "Test Relic A", "Test Relic B"});
    Server_Card *spell = put(p, "Test Sift", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int deckBefore = int(zone(p, ZoneNames::DECK)->getCards().size());
    const QStringList handBefore = names(p, ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage looked;
    ASSERT_EQ(answer(p, game->getPendingResolve()->promptId, -1, looked), Response::RespOk);
    int asked = 0;
    for (int guard = 0; game->getPendingResolve() && guard < 6; ++guard, ++asked) {
        GameEventStorage done;
        // creature: decline; land: take it; artifacts: decline
        const int option = asked == 1 ? 0 : -1;
        ASSERT_EQ(answer(p, game->getPendingResolve()->promptId, option, done), Response::RespOk) << asked;
    }
    EXPECT_EQ(asked, 3);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    QStringList handNow = names(p, ZoneNames::HAND);
    for (const QString &n : handBefore) {
        handNow.removeOne(n);
    }
    EXPECT_EQ(handNow, (QStringList{"Test Plains"}));
    EXPECT_EQ(int(zone(p, ZoneNames::DECK)->getCards().size()), deckBefore - 1);
    EXPECT_EQ(names(p, ZoneNames::DECK).mid(int(deckBefore) - 1 - 3, 3).filter("Test Bear").size(), 1)
        << "the declined cards sit at the bottom";
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(p, undone), Response::RespOk);
    EXPECT_EQ(names(p, ZoneNames::HAND), handBefore);
}

// CR 205.2a: a card of several types counts for each; one pick per type, never two for the same type.
TEST_F(T81047RepeatEachTypesResolverTest, AMultiTypeCardCountsForEachOfItsTypes)
{
    startGame();
    Server_Player *p = players[0];
    stackLibrary(p, {"Test Golem", "Test Bear", "Test Plains", "Test Relic A"});
    Server_Card *spell = put(p, "Test Sift", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QStringList handBefore = names(p, ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage looked;
    ASSERT_EQ(answer(p, game->getPendingResolve()->promptId, -1, looked), Response::RespOk);
    // artifact (golem, relic), creature (golem, bear), land (plains): three passes
    QList<int> offered;
    for (int guard = 0; game->getPendingResolve() && guard < 6; ++guard) {
        const PendingResolve *ask = game->getPendingResolve();
        offered.append(int(ask->spec.options.size()));
        if (offered.size() == 1) {
            // a second pick for the same type is refused
            Command_PromptResponse two;
            two.set_prompt_id(ask->promptId);
            two.add_option(0);
            two.add_option(1);
            ResponseContainer rc(0);
            GameEventStorage bad;
            EXPECT_NE(p->cmdPromptResponse(two, rc, bad), Response::RespOk);
        }
        GameEventStorage done;
        ASSERT_EQ(answer(p, game->getPendingResolve()->promptId, 0, done), Response::RespOk);
    }
    EXPECT_EQ(offered, (QList<int>{2, 1, 1})) << "a card an earlier pass picked is not offered again";
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    QStringList expectedHand = handBefore;
    expectedHand << "Test Golem" << "Test Bear" << "Test Plains";
    QStringList handNow = names(p, ZoneNames::HAND);
    expectedHand.sort();
    handNow.sort();
    EXPECT_EQ(handNow, expectedHand) << "three distinct cards reach the hand";
}

// The dump must only call the types loop automated for shapes the resolver can plan: a PeekAndReveal on the face line
// is not among the SVars, so the parser can't see the pool's producer and keeps the loop manual (Portent of Calamity).
TEST(T81047RepeatEachTypesParse, FaceLineProducerKeepsTheTypesReason)
{
    const rules::CardScript script = rules::CardScript::parse(QStringLiteral(
        "Name:Test Portent\nManaCost:X U\nTypes:Sorcery\n"
        "A:SP$ PeekAndReveal | PeekAmount$ X | ImprintRevealed$ True | SubAbility$ DBRepeatTypes\n"
        "SVar:DBRepeatTypes:DB$ RepeatEach | RepeatTypesFrom$ ValidLibrary Card.IsImprinted | "
        "RepeatSubAbility$ ChooseCard\n"
        "SVar:ChooseCard:DB$ ChooseCard | Choices$ Card.ChosenType+YouOwn+IsImprinted | ChoiceZone$ Library | "
        "RememberChosen$ True\n"));
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    bool seen = false;
    for (const auto &ability : support.abilities) {
        seen = seen || ability.reasons.contains(QStringLiteral("repeat:RepeatEach.types"));
    }
    EXPECT_TRUE(seen);
}

// A producer visible in the SVars (Atraxa's trigger) lets the loop leave the dump.
TEST(T81047RepeatEachTypesParse, SvarProducerLeavesTheTypesReason)
{
    const rules::CardScript script = rules::CardScript::parse(QStringLiteral(
        "Name:Test Atraxa\nManaCost:3\nTypes:Creature Angel\nPT:1/1\n"
        "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Any | Destination$ Battlefield | Execute$ TrigReveal\n"
        "SVar:TrigReveal:DB$ PeekAndReveal | PeekAmount$ 10 | ImprintRevealed$ True | SubAbility$ DBRepeatTypes\n"
        "SVar:DBRepeatTypes:DB$ RepeatEach | RepeatTypesFrom$ ValidLibrary Card.IsImprinted | "
        "RepeatSubAbility$ ChooseCard\n"
        "SVar:ChooseCard:DB$ ChooseCard | Choices$ Card.ChosenType+YouOwn+IsImprinted | ChoiceZone$ Library | "
        "RememberChosen$ True\n"));
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    for (const auto &ability : support.abilities) {
        EXPECT_FALSE(ability.reasons.contains(QStringLiteral("repeat:RepeatEach.types")))
            << ability.reasons.join(",").toStdString();
    }
}

TEST_F(T81047RepeatEachTypesResolverTest, AutomationOffLeavesTheLibraryAlone)
{
    startGame(false, false);
    Server_Player *p = players[0];
    stackLibrary(p, {"Test Bear", "Test Plains", "Test Relic A", "Test Relic B"});
    Server_Card *spell = put(p, "Test Sift", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QString deckBefore = names(p, ZoneNames::DECK).join(',');
    GameEventStorage ges;
    resolve(p, spell, ges);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(names(p, ZoneNames::DECK).join(','), deckBefore);
}

TEST_F(T81047RepeatEachTypesResolverTest, AGraveyardPoolStaysManual)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(p, "Test Gravetypes", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    resolve(p, spell, ges);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_NE(zone(p, ZoneNames::STACK)->getCard(spell->getId()), nullptr) << "the spell stays on the stack";
}

} // namespace
