/** @file t8_646_new_mechanics_and_one_off_effects_test.cpp
 *  @brief t8-646: Draft offers three spellbook cards and conjures the one picked into the hand. Uses
 * made-up scripts only.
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
#include <QRegularExpression>
#include <QSet>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_shuffle.pb.h>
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

/// Picks the lowest candidate, as the server's Fisher-Yates shuffle calls rand(start, i).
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

const char *kDraftScript = "Name:Test Draft\nManaCost:R\nTypes:Sorcery\n"
                           "A:SP$ Draft | Spellbook$ Test Bear,Test Bolt,Test Forest,Test Wolf,Test Missing\n";

const char *kDraftPut = "Name:Test Draft Put\nManaCost:R\nTypes:Sorcery\n"
                        "A:SP$ Draft | Spellbook$ Test Forest | RememberDrafted$ True | SubAbility$ DBPut\n"
                        "SVar:DBPut:DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | Defined$ Remembered | "
                        "Tapped$ True | SubAbility$ DBCleanup\n"
                        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";

const char *kDraftPlay = "Name:Test Draft Play\nManaCost:R\nTypes:Sorcery\n"
                         "A:SP$ Draft | Spellbook$ Test Bolt | RememberDrafted$ True | SubAbility$ DBExile\n"
                         "SVar:DBExile:DB$ ChangeZone | Origin$ Hand | Destination$ Exile | Defined$ Remembered | "
                         "SubAbility$ DBEffect\n"
                         "SVar:DBEffect:DB$ Effect | RememberObjects$ RememberedCard | StaticAbilities$ Play | "
                         "ExileOnMoved$ Exile | SubAbility$ DBCleanup\n"
                         "SVar:Play:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | "
                         "AffectedZone$ Exile | Description$ Until the end of turn, you may play that card.\n"
                         "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";

const char *kScripts[][2] = {
    {"draftplay", kDraftPlay},
    {"draftput", kDraftPut},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 1\n"},
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    {"wolf", "Name:Test Wolf\nManaCost:2 G\nTypes:Creature Wolf\nPT:3/3\n"},
    {"draft", kDraftScript},
};

class T8646Test : public ::testing::Test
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

    static std::string makeDeck()
    {
        DeckList deck;
        for (int i = 0; i < 4; ++i) {
            deck.addCard("Test Draft", "main");
        }
        for (int i = 0; i < 4; ++i) {
            deck.addCard("Test Draft Put", "main");
        }
        for (int i = 0; i < 4; ++i) {
            deck.addCard("Test Draft Play", "main");
        }
        for (int i = 0; i < 6; ++i) {
            deck.addCard("Test Bolt", "main");
        }
        for (int i = 0; i < 26; ++i) {
            deck.addCard("Test Bear", "main");
        }
        return deck.writeToString_Native().toStdString();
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

    /// Activates the wand's ability and returns the ability token on the stack.
    Server_Card *activateWand(Server_Card *wand)
    {
        Command_ActivateAbility activate;
        activate.set_card_id(wand->getId());
        activate.set_ability_index(0);
        activate.set_pay_cost(false);
        ResponseContainer rc(0);
        GameEventStorage ges;
        if (players[0]->cmdActivateAbility(activate, rc, ges) != Response::RespOk) {
            return nullptr;
        }
        return zone(players[0], ZoneNames::STACK)->getCards().last();
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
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

    static QList<int> ids(Server_Player *player, const char *zoneName)
    {
        QList<int> out;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            out.append(card->getId());
        }
        return out;
    }

    static QSet<int> idSet(Server_Player *player, const char *zoneName)
    {
        QSet<int> out;
        for (int id : ids(player, zoneName)) {
            out.insert(id);
        }
        return out;
    }

    static QString refusal(const GameEventStorage &ges)
    {
        QString partial;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    return QString::fromStdString(notice.reason());
                }
                if (notice.notice_type() == Event_GameLogNotice::CARD_PARTIALLY_RESOLVED) {
                    partial = QString::fromStdString(notice.reason());
                }
            }
        }
        return partial;
    }

    static bool shuffled(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            if (item->getGameEvent().HasExtension(Event_Shuffle::ext)) {
                return true;
            }
        }
        return false;
    }
};

} // namespace

TEST_F(T8646Test, DraftOfAPlainSpellbookIsSupportedAndOneWithAnythingElseIsNot)
{
    const rules::FaceSupport s =
        rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(kDraftScript)).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported);
    QString remembered = QString::fromLatin1(kDraftScript);
    remembered.replace(QStringLiteral("Spellbook$"), QStringLiteral("RememberDrafted$ True | Spellbook$"));
    EXPECT_FALSE(rules::checkSupport(rules::CardScript::parse(remembered).faces[0]).abilities[0].supported)
        << "nothing reads the remembered card";
    QString empty = QString::fromLatin1(kDraftScript);
    empty.replace(QRegularExpression(QStringLiteral("Spellbook\\$ [^\\n]*")), QStringLiteral("Spellbook$ "));
    EXPECT_FALSE(rules::checkSupport(rules::CardScript::parse(empty).faces[0]).abilities[0].supported);
}

TEST_F(T8646Test, DraftOffersThreeKnownCardsAndTheChosenOneGoesToHandAndUndoRemovesIt)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Draft", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int handBefore = int(zone(players[0], ZoneNames::HAND)->getCards().size());
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusal(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the caster is asked which card to draft";
    EXPECT_EQ(int(zone(players[0], ZoneNames::HAND)->getCards().size()), handBefore);
    GameEventStorage answered;
    EXPECT_NE(answer(players[1], game->getPendingResolve()->promptId, {0}, answered), Response::RespOk)
        << "only the caster answers";
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {1}, answered), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    Server_CardZone *hand = zone(players[0], ZoneNames::HAND);
    ASSERT_EQ(int(hand->getCards().size()), handBefore + 1);
    const Server_Card *drafted = hand->getCards().last();
    EXPECT_TRUE(QStringList({"Test Bear", "Test Bolt", "Test Forest", "Test Wolf"}).contains(drafted->getName()))
        << drafted->getName().toStdString();
    EXPECT_FALSE(drafted->getFaceDown());
    EXPECT_FALSE(drafted->getDestroyOnZoneChange()) << "a real card, not a token";
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(int(hand->getCards().size()), handBefore);
}

namespace
{
bool draftSupported(const QString &text)
{
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    return !s.abilities.isEmpty() && s.abilities[0].supported;
}
} // namespace

TEST_F(T8646Test, RememberedDraftIsSupportedOnlyWhenTheNextLinkMovesTheDraftedCard)
{
    EXPECT_TRUE(draftSupported(QString::fromLatin1(kDraftPut)));
    QString exiled = QString::fromLatin1(kDraftPut);
    exiled.replace(QStringLiteral("Destination$ Battlefield"), QStringLiteral("Destination$ Exile"));
    EXPECT_FALSE(draftSupported(exiled)) << "Tapped$ is for the battlefield only";
    exiled.replace(QStringLiteral(" | Tapped$ True"), QString());
    EXPECT_TRUE(draftSupported(exiled));
    QString graveyard = QString::fromLatin1(kDraftPut);
    graveyard.replace(QStringLiteral("Destination$ Battlefield"), QStringLiteral("Destination$ Graveyard"));
    EXPECT_FALSE(draftSupported(graveyard));
    QString noMove = QString::fromLatin1(kDraftPut);
    noMove.replace(QStringLiteral("SubAbility$ DBPut"), QStringLiteral("SubAbility$ DBCleanup"));
    EXPECT_FALSE(draftSupported(noMove));
}

TEST_F(T8646Test, RememberedDraftPutsTheDraftedCardOnTheBattlefieldTappedAndUndoRemovesIt)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Draft Put", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int handBefore = int(zone(players[0], ZoneNames::HAND)->getCards().size());
    const int tableBefore = int(zone(players[0], ZoneNames::TABLE)->getCards().size());
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusal(ges).toStdString();
    if (game->getPendingResolve()) {
        GameEventStorage answered;
        ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, answered), Response::RespOk);
    }
    EXPECT_EQ(int(zone(players[0], ZoneNames::HAND)->getCards().size()), handBefore);
    Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
    ASSERT_EQ(int(table->getCards().size()), tableBefore + 1);
    EXPECT_EQ(table->getCards().last()->getName(), QStringLiteral("Test Forest"));
    EXPECT_TRUE(table->getCards().last()->getTapped());
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(int(table->getCards().size()), tableBefore);
}

TEST_F(T8646Test, ADraftedCardIsExiledAndPlayableThisTurnAndUndoTakesBothBack)
{
    EXPECT_TRUE(draftSupported(QString::fromLatin1(kDraftPlay)));
    startGame();
    Server_Card *spell = put(players[0], "Test Draft Play", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int handBefore = int(zone(players[0], ZoneNames::HAND)->getCards().size());
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusal(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answered;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, answered), Response::RespOk);
    EXPECT_EQ(int(zone(players[0], ZoneNames::HAND)->getCards().size()), handBefore);
    Server_CardZone *exile = zone(players[0], ZoneNames::EXILE);
    ASSERT_EQ(int(exile->getCards().size()), 1);
    EXPECT_EQ(exile->getCards().first()->getName(), QStringLiteral("Test Bolt"));
    ASSERT_EQ(game->getPlayBook().all().size(), 1) << "the drafted card may be played";
    EXPECT_EQ(game->getPlayBook().all().first().card.data(), exile->getCards().first());
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_TRUE(exile->getCards().isEmpty());
    EXPECT_TRUE(game->getPlayBook().all().isEmpty());
}
