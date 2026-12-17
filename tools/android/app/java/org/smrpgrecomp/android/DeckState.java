// (SMRPG Android) What the game says of itself at one moment, for the panel of the second screen (DeckView.java): the
// JSON of runtime/hle/deck.c, with the words already in the menu's language or in the game's own.
package org.smrpgrecomp.android;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.List;

final class DeckState {
    static final class Unit {
        String name, status = "", weak = "", resists = "", immune = "";
        int level, hp, maxHp, next;                 // next: the EXP to the next level (-1: there is none)
        boolean known;                              // an enemy whose HP and weaknesses the player has found out (Thought Peek)
        final List<String> gear = new ArrayList<>();
        int[] stats = new int[0];                   // attack, defense, magic attack, magic defense, speed (words.stats)
    }
    static final class Item {
        String name, about;
        int count;                                  // 0: not a thing to count (the diary)
    }
    static final class Bag { final List<Item> items = new ArrayList<>(), keys = new ArrayList<>(), diary = new ArrayList<>(); }

    boolean playing, battle;
    String place = "";
    int coins, frog, stars, fp, maxFp, gauge;
    long seconds;
    final List<Unit> party = new ArrayList<>(), foes = new ArrayList<>();
    JSONObject options = new JSONObject(), words = new JSONObject();

    String word(String key) { return words.optString(key); }

    static DeckState parse(String json) throws JSONException {
        JSONObject o = new JSONObject(json);
        DeckState s = new DeckState();
        s.playing = o.optInt("play") != 0;
        s.battle = o.optInt("battle") != 0;
        s.place = o.optString("place");
        s.coins = o.optInt("coins");
        s.frog = o.optInt("frog");
        s.stars = o.optInt("stars");
        s.fp = o.optInt("fp");
        s.maxFp = o.optInt("mfp");
        s.gauge = o.optInt("gauge");
        s.seconds = o.optLong("time");
        units(o.optJSONArray("party"), s.party);
        units(o.optJSONArray("foes"), s.foes);
        if (o.has("opt")) s.options = o.getJSONObject("opt");
        if (o.has("w")) s.words = o.getJSONObject("w");
        return s;
    }

    private static void units(JSONArray a, List<Unit> to) throws JSONException {
        for (int i = 0; a != null && i < a.length(); i++) {
            JSONObject o = a.getJSONObject(i);
            Unit u = new Unit();
            u.name = o.getString("n");
            u.hp = o.getInt("hp");
            u.maxHp = o.getInt("mhp");
            u.level = o.optInt("lv");
            u.next = o.optInt("next", -1);
            u.status = o.optString("st");
            u.known = o.optInt("known") != 0;
            u.weak = o.optString("weak");
            u.resists = o.optString("res");
            u.immune = o.optString("imm");
            JSONArray g = o.optJSONArray("eq");
            for (int k = 0; g != null && k < g.length(); k++) if (!g.getString(k).isEmpty()) u.gear.add(g.getString(k));
            g = o.optJSONArray("v");
            if (g != null) {
                u.stats = new int[g.length()];
                for (int k = 0; k < u.stats.length; k++) u.stats[k] = g.getInt(k);
            }
            to.add(u);
        }
    }

    static Bag bag(String json) throws JSONException {
        JSONObject o = new JSONObject(json);
        Bag b = new Bag();
        list(o.optJSONArray("items"), b.items);
        list(o.optJSONArray("keys"), b.keys);
        list(o.optJSONArray("diary"), b.diary);
        return b;
    }
    private static void list(JSONArray a, List<Item> to) throws JSONException {
        for (int i = 0; a != null && i < a.length(); i++) {
            JSONObject o = a.getJSONObject(i);
            Item t = new Item();
            t.name = o.getString("n");
            t.about = o.optString("d");
            t.count = o.optInt("c");
            to.add(t);
        }
    }
}
