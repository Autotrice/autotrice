/** @file t8_626_mana_triggers_with_effects_test.cpp
 *  @brief MANA-QW: TapsForMana triggers whose effect is `ManaReflected | ReflectProperty$ Produced` (Kinnan, Dictate of
 *         Karametra) and `ManaReflected | ReflectProperty$ Is` abilities (Mox Amber, Plaza of Heroes), with the real
 *         Forge scripts; undo restores.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>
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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"mountain", "Name:Mountain\nTypes:Basic Land Mountain\n"},
    {"essence",
     "Name:Test Essence\nManaCost:1 G G\nTypes:Legendary Enchantment\n"
     "T:Mode$ TapsForMana | ValidCard$ Land.YouCtrl | TriggerZones$ Battlefield | Execute$ DBRepeat | Static$ True\n"
     "SVar:DBRepeat:DB$ RepeatEach | RepeatCards$ Land.YouCtrl+!TriggeredCard+sharesNameWith TriggeredCard | "
     "RepeatSubAbility$ DBManaReflect\n"
     "SVar:DBManaReflect:DB$ ManaReflected | ColorOrType$ Type | ReflectProperty$ Produced | Defined$ You\n"},
};

std::string makeDeck(const QStringList &extra = {})
{
    DeckList deck;
    deck.addCard("Test Essence", "main");
    for (const QString &name : extra) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
        deck.addCard("Mountain", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

class ManaTest : public ::testing::Test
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

    void startGame(bool automate = true, const QStringList &extra = {})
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
                          .automateCardEffects = automate};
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
            cmd.set_deck(makeDeck(extra));
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    /// The card's P/T after the statics are recomputed, as they are after every client command.
    QString ptOf(const Server_Card *card)
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
        return card->getPT();
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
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

    /// Moves @p count cards from the library into @p player's hand; returns how many moved.
    static int drawToHand(Server_Player *player, int count)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        int moved = 0;
        for (int i = 0; i < count && deck && hand && !deck->getCards().isEmpty(); ++i) {
            CardToMove move;
            move.set_card_id(0);
            GameEventStorage ges;
            if (player->moveCard(ges, deck, {&move}, hand, 0, 0) != Response::RespOk) {
                break;
            }
            ++moved;
        }
        return moved;
    }

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += pool(player, QString::fromLatin1(name));
        }
        return n;
    }

    struct Tapped
    {
        Response::ResponseCode code;
        Response_TapForMana response;
        bool hasResponse = false;
    };

    static Tapped tap(Server_Player *player,
                      const Server_Card *card,
                      GameEventStorage &ges,
                      int ability = 0,
                      const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static QString reasonOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        const auto notices = noticesOf(ges, type);
        return notices.isEmpty() ? QString() : QString::fromStdString(notices.first().reason());
    }
};

} // namespace

TEST(T8_626_ManaTriggerParse, RepeatedReflectedManaIsReadAsACountedBonus)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(kScripts[2][1]));
    const QList<rules::ManaBonus> bonuses = rules::manaBonuses(script.faces[0]);
    ASSERT_EQ(bonuses.size(), 1);
    EXPECT_TRUE(bonuses[0].reflectProduced);
    EXPECT_TRUE(bonuses[0].repeatEach);
    EXPECT_TRUE(bonuses[0].repeatExcludesTapped);
    EXPECT_TRUE(bonuses[0].unsupported.isEmpty()) << bonuses[0].unsupported.join(',').toStdString();
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    for (const auto &ability : support.abilities) {
        EXPECT_TRUE(ability.reasons.isEmpty()) << ability.reasons.join(',').toStdString();
    }
}

TEST(T8_626_ManaTriggerParse, ARepeatedEffectThatIsNotManaStaysManual)
{
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:T\nTypes:Enchantment\n"
                       "T:Mode$ TapsForMana | ValidCard$ Land | Execute$ R | Static$ True\n"
                       "SVar:R:DB$ RepeatEach | RepeatCards$ Land.YouCtrl | RepeatSubAbility$ D\n"
                       "SVar:D:DB$ DealDamage | Defined$ You | NumDmg$ 1\n"));
    EXPECT_TRUE(rules::manaBonuses(script.faces[0]).isEmpty());
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    bool any = false;
    for (const auto &ability : support.abilities) {
        any = any || ability.reasons.contains(QStringLiteral("trigger-mana:effect"));
    }
    EXPECT_TRUE(any);
}

namespace
{
QList<rules::ManaBonus> reflectedBonuses(const char *validCard, const char *repeatCards, const char *defined)
{
    const QString text = QStringLiteral("Name:T\nTypes:Enchantment\n"
                                        "T:Mode$ TapsForMana | ValidCard$ ") +
                         QString::fromLatin1(validCard) +
                         QStringLiteral(" | Execute$ R | Static$ True\nSVar:R:DB$ RepeatEach | RepeatCards$ ") +
                         QString::fromLatin1(repeatCards) +
                         QStringLiteral(" | RepeatSubAbility$ D\nSVar:D:DB$ ManaReflected | ColorOrType$ Type | "
                                        "ReflectProperty$ Produced | Defined$ ") +
                         QString::fromLatin1(defined) + QLatin1Char('\n');
    return rules::manaBonuses(rules::CardScript::parse(text).faces[0]);
}
} // namespace

TEST(T8_626_ManaTriggerParse, DefinedYouNeedsYouCtrlOnEveryAlternative)
{
    const char *rep = "Land.YouCtrl";
    EXPECT_TRUE(reflectedBonuses("Land.YouCtrl", rep, "You")[0].unsupported.isEmpty());
    EXPECT_FALSE(reflectedBonuses("Land.!YouCtrl", rep, "You")[0].unsupported.isEmpty());
    EXPECT_FALSE(reflectedBonuses("Land.YouCtrl,Artifact.OppCtrl", rep, "You")[0].unsupported.isEmpty());
}

TEST(T8_626_ManaTriggerParse, TriggeredCardExclusionIsReadOnlyAsASingleTrailingSuffix)
{
    const char *vc = "Land.YouCtrl";
    EXPECT_TRUE(reflectedBonuses(vc, "Land.YouCtrl+!TriggeredCard", "You")[0].unsupported.isEmpty());
    EXPECT_FALSE(reflectedBonuses(vc, "Land.!TriggeredCard+YouCtrl", "You")[0].unsupported.isEmpty());
    EXPECT_FALSE(reflectedBonuses(vc, "Land.YouCtrl+!TriggeredCard,Artifact.YouCtrl", "You")[0].unsupported.isEmpty());
}

/// One reflected mana per OTHER land you control with the tapped land's name; undo takes it back.
TEST_F(ManaTest, SasayasEssenceAddsOneReflectedManaPerOtherLandOfTheSameName)
{
    startGame();
    put(players[0], "Test Essence");
    Server_Card *f1 = put(players[0], "Forest");
    put(players[0], "Forest");
    put(players[0], "Forest");
    Server_Card *m1 = put(players[0], "Mountain");
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], f1, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 3); // 1 + two other Forests
    ASSERT_EQ(tap(players[0], m1, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 1); // no other Mountain
    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 0);
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_FALSE(f1->getTapped());
    // The opponent's lands are not "you control": no bonus for them.
    Server_Card *theirs = put(players[1], "Forest");
    put(players[1], "Forest");
    ASSERT_EQ(tap(players[1], theirs, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[1], "g"), 1);
}

/// A phased-out land of the same name is not counted by the repeated reflected mana.
TEST_F(ManaTest, SasayasEssenceSkipsPhasedOutLands)
{
    startGame();
    put(players[0], "Test Essence");
    Server_Card *f1 = put(players[0], "Forest");
    put(players[0], "Forest");
    Server_Card *phased = put(players[0], "Forest");
    phased->setPhasedOut(true);
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], f1, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 2); // 1 + one other Forest; the phased-out one is skipped
}
