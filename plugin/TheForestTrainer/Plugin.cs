// TheForestTrainer - BepInEx 5 plugin (copy-file install).
//
// Install: copy TheForestTrainer.dll into <game>\BepInEx\plugins\ and launch
// the game through Steam with a BepInEx pack present. This DLL is the
// in-process sibling of the external trainer exe in ../src: same features
// (God Mode, Stamina, Hunger, Thirst, Sanity, Armor, Fly), toggled with
// F1..F7 and configurable in BepInEx/config/jovanrgb.theforesttrainer.cfg.
//
// The game's own assemblies (Assembly-CSharp, UnityEngine.Input/KeyCode,
// CharacterController) are touched only through reflection at runtime, so
// this project compiles in CI with just BepInEx.dll (real, downloaded) plus
// a minimal UnityEngine stub -- no proprietary game files are needed or
// redistributed. If a future game patch renames a field, the plugin logs
// which stat fields it found and the names can be adjusted in code/config.
using System;
using System.Collections.Generic;
using System.Reflection;
using BepInEx;
using BepInEx.Configuration;
using UnityEngine;

namespace TheForestTrainer
{
    [BepInPlugin("jovanrgb.theforesttrainer", "The Forest Trainer (BepInEx)", "1.12.7")]
    public class TheForestTrainerPlugin : BaseUnityPlugin
    {
        // ---------- config ----------
        private ConfigEntry<bool> _god, _stamina, _hunger, _thirst, _sanity, _armor;
        private ConfigEntry<bool> _buildNoRes, _instantBuild;
        private ConfigEntry<float> _godVal, _staminaVal, _hungerVal, _thirstVal, _sanityVal, _armorVal;
        private ConfigEntry<float> _flySpeed;
        private ConfigEntry<int> _addItemId, _addItemAmount;
        private ConfigEntry<string> _addItemName;

        // ---------- reflection caches ----------
        private Type _inputType, _keyCodeType, _statsType, _charControllerType;
        private MethodInfo _getKeyDown, _getKey, _getAxis;
        private readonly Dictionary<string, object> _keyCache = new Dictionary<string, object>();

        private object _statsInstance;
        private readonly List<StatBinding> _bindings = new List<StatBinding>();
        private bool _bindingsLogged;

        // BuildHack: the game's own dev-console flag (Cheats.Creative).
        // One static bool gates BOTH no-resource building and fast/instant
        // ingredient delivery in the game's construction code, so the two
        // toggles below simply OR into that single field.
        private Type _cheatsType;
        private FieldInfo _creativeField;
        private PropertyInfo _creativeProp;
        // Official stat cheat flags (Cheats.GodMode etc. drive PlayerStats
        // internally: GodMode pins Health to 100, InfiniteEnergy pins
        // Energy/Stamina to 100, NoSurvival disables starvation/thirst damage).
        private FieldInfo _godModeField, _infiniteEnergyField, _noSurvivalField;
        private bool _cheatsFlagsLogged;
        private bool _buildBoundLogged;
        private bool _statsWarned;
        private bool _buildHackStateKnown;
        private bool _buildHackState;

        // Add Item (selectable by ID in config, F10 to add)
        private FieldInfo _inventoryField;
        private Type _playerInvType, _itemDbType;
        private MethodInfo _addItemMethod, _itemByIdMethod, _itemIdByNameMethod;

        private Transform _playerRoot;
        private Component _charController;
        private bool _flyOn;
        private float _nextResolveAt;
        private float _nextFreezeAt;

        private class StatBinding
        {
            public string Label;
            public FieldInfo Field;
            public PropertyInfo Prop;
            public bool IsInt;
            public Func<bool> IsOn;
            public Func<float> FreezeValue;
            // For nested data (Sanity is SanityData.CurrentSanity): resolves
            // the object that actually owns Field at apply time.
            public Func<object> TargetResolver;

            public bool IsUsable { get { return Field != null || Prop != null; } }

            public string MemberName
            {
                get { return Field != null ? Field.Name : (Prop != null ? Prop.Name : "<none>"); }
            }

            public void Apply(object instance)
            {
                if (instance == null || !IsUsable) return;
                float v = FreezeValue();
                try
                {
                    if (Field != null) Field.SetValue(instance, IsInt ? (object)(int)v : (object)v);
                    else Prop.SetValue(instance, v, null);
                }
                catch (Exception) { /* field may be read-only in some builds */ }
            }
        }

        // Unity messages are invoked by name by BepInEx/Unity (private, no override).
        private void Awake()
        {
            _god = Config.Bind("Toggles", "GodModeHealth", false, "Freeze health (hotkey F1)");
            _stamina = Config.Bind("Toggles", "Stamina", false, "Freeze stamina (hotkey F2)");
            _hunger = Config.Bind("Toggles", "Hunger", false, "Freeze hunger (hotkey F3)");
            _thirst = Config.Bind("Toggles", "Thirst", false, "Freeze thirst (hotkey F4)");
            _sanity = Config.Bind("Toggles", "Sanity", false, "Freeze sanity (hotkey F5)");
            _armor = Config.Bind("Toggles", "Armor", false, "Freeze armor (hotkey F6)");
            _buildNoRes = Config.Bind("Toggles", "BuildNoResource", false,
                "Build without consuming resources - game BuildHack flag Cheats.Creative (hotkey F8)");
            _instantBuild = Config.Bind("Toggles", "InstantBuild", false,
                "Instant/fast building - same BuildHack flag Cheats.Creative; hold the Build button to fill blueprints fast (hotkey F9)");

            _godVal = Config.Bind("Values", "Health", 100f, "Health freeze value");
            _staminaVal = Config.Bind("Values", "Stamina", 100f, "Stamina freeze value");
            _hungerVal = Config.Bind("Values", "Hunger", 1f, "Hunger freeze value (PlayerStats.Fullness, scale 0-1; 1 = full)");
            _thirstVal = Config.Bind("Values", "Thirst", 0f, "Thirst freeze value (PlayerStats.Thirst, scale 0-1; 0 = not thirsty)");
            _sanityVal = Config.Bind("Values", "Sanity", 100f, "Sanity freeze value (Sanity.CurrentSanity, 0-100)");
            _armorVal = Config.Bind("Values", "Armor", 2000f, "Armor freeze value (PlayerStats.Armor int, clamped 0-2000 by the game)");
            _flySpeed = Config.Bind("Fly", "Speed", 8f, "Fly speed in m/s (hotkey F7 toggles Fly)");
            _addItemId = Config.Bind("Items", "AddItemId", 57,
                "Item ID to add when pressing F10 (57=Stick). Full ID list: https://commands.gg/theforest/items");
            _addItemAmount = Config.Bind("Items", "AddItemAmount", 0,
                "Amount to add; 0 = fill to max like the dev-console additem command (game caps it to storage)");
            _addItemName = Config.Bind("Items", "AddItemName", "",
                "Optional item NAME to add with F10 instead of AddItemId, e.g. katana or crafted bow (case-insensitive, "
                + "resolved through the game's ItemDatabase). Leave empty to use AddItemId.");

            Logger.LogInfo("The Forest Trainer (BepInEx) loaded.");
            Logger.LogInfo("Hotkeys: F1 God, F2 Stamina, F3 Hunger, F4 Thirst, F5 Sanity, F6 Armor, F7 Fly, F8 Build No Resource, F9 Instant Build, F10 Add Item (Items.AddItemId in config).");
            Logger.LogInfo("Fly keys while flying: Space up, LeftCtrl/C down. Close the dev console (F1) before using hotkeys.");
            InitInputReflection();
            InitGameTypes();
        }

        private void OnDestroy()
        {
            if (_flyOn) SetCharControllerEnabled(true);
            SetCreative(false);  // never leave BuildHack on after unload
            SetStaticBoolField(_godModeField, false);
            SetStaticBoolField(_infiniteEnergyField, false);
            SetStaticBoolField(_noSurvivalField, false);
        }

        private void Update()
        {
            if (_inputType == null) InitInputReflection();

            if (KeyDown("F1")) Toggle(_god, "GodMode/Health");
            if (KeyDown("F2")) Toggle(_stamina, "Stamina");
            if (KeyDown("F3")) Toggle(_hunger, "Hunger");
            if (KeyDown("F4")) Toggle(_thirst, "Thirst");
            if (KeyDown("F5")) Toggle(_sanity, "Sanity");
            if (KeyDown("F6")) Toggle(_armor, "Armor");
            if (KeyDown("F7")) ToggleFly();
            if (KeyDown("F8")) Toggle(_buildNoRes, "Build: No Resource");
            if (KeyDown("F9")) Toggle(_instantBuild, "Build: Instant Build");
            if (KeyDown("F10")) AddConfiguredItem();

            if (_flyOn) FlyStep();

            float now = Time.realtimeSinceStartup;
            if (now >= _nextResolveAt)
            {
                _nextResolveAt = now + 1.0f;
                TryResolveStats();
            }
            if (now >= _nextFreezeAt)
            {
                _nextFreezeAt = now + 0.1f;
                ApplyStats();
                ApplyBuildHack();
                ApplyCheatsFlags();
            }
        }

        private void Toggle(ConfigEntry<bool> cfg, string label)
        {
            cfg.Value = !cfg.Value;
            Logger.LogInfo(label + " freeze " + (cfg.Value ? "ON" : "OFF"));
        }

        // ================= stats (reflection over game types) =================
        private void InitGameTypes()
        {
            if (_statsType == null) _statsType = FindTypeByName("PlayerStats");
            _charControllerType = FindType("UnityEngine.CharacterController");
            if (_statsType == null && !_statsWarned)
            {
                _statsWarned = true;
                Logger.LogWarning("PlayerStats type not found yet (in menu? it retries while playing).");
            }
            // Bound the BuildHack flag: Cheats.Creative (static bool), the
            // exact field the dev-console `buildhack` command toggles.
            if (_cheatsType == null) _cheatsType = FindTypeByName("Cheats");
            if (_cheatsType != null && _creativeField == null && _creativeProp == null)
            {
                const BindingFlags flags = BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic;
                FieldInfo f = _cheatsType.GetField("Creative", flags);
                if (f != null && f.FieldType == typeof(bool)) _creativeField = f;
                else
                {
                    PropertyInfo p = _cheatsType.GetProperty("Creative", flags);
                    if (p != null && p.PropertyType == typeof(bool) && p.CanWrite) _creativeProp = p;
                }
                if ((_creativeField != null || _creativeProp != null) && !_buildBoundLogged)
                {
                    _buildBoundLogged = true;
                    Logger.LogInfo("BuildHack bound: Cheats.Creative - drives both No Resource and Instant Build "
                        + "(same flag as the dev-console 'buildhack' command).");
                }
            }
            // Official stat flags on the same Cheats class.
            if (_cheatsType != null && (_godModeField == null || _infiniteEnergyField == null || _noSurvivalField == null))
            {
                const BindingFlags sflags = BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic;
                if (_godModeField == null) { FieldInfo f = _cheatsType.GetField("GodMode", sflags); if (f != null && f.FieldType == typeof(bool)) _godModeField = f; }
                if (_infiniteEnergyField == null) { FieldInfo f = _cheatsType.GetField("InfiniteEnergy", sflags); if (f != null && f.FieldType == typeof(bool)) _infiniteEnergyField = f; }
                if (_noSurvivalField == null) { FieldInfo f = _cheatsType.GetField("NoSurvival", sflags); if (f != null && f.FieldType == typeof(bool)) _noSurvivalField = f; }
                if (_godModeField != null && _infiniteEnergyField != null && _noSurvivalField != null && !_cheatsFlagsLogged)
                {
                    _cheatsFlagsLogged = true;
                    Logger.LogInfo("Cheats stat flags bound: GodMode / InfiniteEnergy / NoSurvival "
                        + "(the game's own godmode/energyhack/survival toggles).");
                }
            }
        }

        private static void SetStaticBoolField(FieldInfo f, bool value)
        {
            if (f == null) return;
            try { f.SetValue(null, value); } catch (Exception) { }
        }

        private void ApplyCheatsFlags()
        {
            // Primary stat mechanism: the game's own PlayerStats code checks
            // these every frame (GodMode pins Health, InfiniteEnergy pins
            // Energy+Stamina, NoSurvival stops survival damage), so this
            // works even where direct field writes get replicated away.
            SetStaticBoolField(_godModeField, _god != null && _god.Value);
            SetStaticBoolField(_infiniteEnergyField, _stamina != null && _stamina.Value);
            bool noSurvival = (_hunger != null && _hunger.Value)
                || (_thirst != null && _thirst.Value)
                || (_sanity != null && _sanity.Value);
            SetStaticBoolField(_noSurvivalField, noSurvival);
        }

        private bool SetCreative(bool value)
        {
            try
            {
                if (_creativeField != null) { _creativeField.SetValue(null, value); return true; }
                if (_creativeProp != null) { _creativeProp.SetValue(null, value, null); return true; }
            }
            catch (Exception) { }
            return false;
        }

        private void ApplyBuildHack()
        {
            if (_creativeField == null && _creativeProp == null) return;
            bool want = (_buildNoRes != null && _buildNoRes.Value)
                     || (_instantBuild != null && _instantBuild.Value);
            if (!SetCreative(want)) return;
            if (!_buildHackStateKnown || _buildHackState != want)
            {
                _buildHackStateKnown = true;
                _buildHackState = want;
                Logger.LogInfo("BuildHack (No Resource + Instant Build) " + (want ? "ON" : "OFF"));
            }
        }

        private void TryResolveStats()
        {
            if (_statsType == null || (_creativeField == null && _creativeProp == null)
                || _godModeField == null || _infiniteEnergyField == null || _noSurvivalField == null) InitGameTypes();
            if (_statsType == null) return;

            object found = GetSingleton(_statsType);
            if (found == null) found = GetStatsViaTheForestPlayer();
            if (found == null) found = GetStatsViaCameraParents();
            if (found == null) return;

            if (!ReferenceEquals(found, _statsInstance) || _bindings.Count == 0)
            {
                _statsInstance = found;
                BuildBindings();
            }
        }

        private void BuildBindings()
        {
            _bindings.Clear();
            // Real PlayerStats layout (verified against the game's class):
            // Health/HealthTarget/Stamina/Energy float 0-100, Fullness float
            // 0-1 (=hunger, 1=full), Thirst float 0-1 (0=not thirsty),
            // Armor int 0-2000, Sanity is a nested SanityData.CurrentSanity.
            _bindings.Add(MakeBinding("Health", new[] { "health" }, _god, _godVal));
            _bindings.Add(MakeBinding("HealthTarget", new[] { "healthtarget" }, _god, _godVal));
            _bindings.Add(MakeBinding("Stamina", new[] { "stamina" }, _stamina, _staminaVal));
            _bindings.Add(MakeBinding("Energy", new[] { "energy" }, _stamina, _staminaVal));
            _bindings.Add(MakeBinding("Hunger", new[] { "fullness" }, _hunger, _hungerVal));
            _bindings.Add(MakeBinding("Thirst", new[] { "thirst" }, _thirst, _thirstVal));
            _bindings.Add(MakeSanityBinding());
            _bindings.Add(MakeIntBinding("Armor", new[] { "armor" }, _armor, _armorVal));

            if (!_bindingsLogged)
            {
                _bindingsLogged = true;
                foreach (var b in _bindings)
                    Logger.LogInfo("Stat field " + b.Label + " -> " + (_statsType.Name + "." + b.MemberName));
                Logger.LogWarning("If any stat above says <none>, that field name differs in this game build; "
                    + "the freeze for it stays inactive until the name is updated in Plugin.cs.");
            }
        }

        private StatBinding MakeBinding(string label, string[] candidates, ConfigEntry<bool> on, ConfigEntry<float> val)
        {
            var b = new StatBinding { Label = label, IsOn = () => on.Value, FreezeValue = () => val.Value };
            const BindingFlags flags = BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic;
            // Exact (case-insensitive) name first, then substring.
            foreach (var f in _statsType.GetFields(flags))
            {
                if (f.FieldType != typeof(float)) continue;
                foreach (var c in candidates)
                    if (string.Equals(f.Name, c, StringComparison.OrdinalIgnoreCase)) { b.Field = f; return b; }
            }
            foreach (var f in _statsType.GetFields(flags))
            {
                if (f.FieldType != typeof(float)) continue;
                string n = f.Name.ToLowerInvariant();
                foreach (var c in candidates)
                    if (n.Contains(c)) { b.Field = f; return b; }
            }
            foreach (var p in _statsType.GetProperties(flags))
            {
                if (p.PropertyType != typeof(float) || !p.CanRead || !p.CanWrite) continue;
                foreach (var c in candidates)
                    if (string.Equals(p.Name, c, StringComparison.OrdinalIgnoreCase)) { b.Prop = p; return b; }
            }
            return b;
        }

        private StatBinding MakeSanityBinding()
        {
            var b = new StatBinding { Label = "Sanity", IsOn = () => _sanity.Value, FreezeValue = () => _sanityVal.Value };
            const BindingFlags flags = BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic;
            FieldInfo sanityField = _statsType.GetField("Sanity", flags);
            if (sanityField != null)
            {
                FieldInfo cur = sanityField.FieldType.GetField("CurrentSanity", flags);
                if (cur != null && cur.FieldType == typeof(float))
                {
                    b.Field = cur;
                    FieldInfo sf = sanityField;
                    b.TargetResolver = () =>
                    {
                        try { return sf.GetValue(_statsInstance); } catch (Exception) { return null; }
                    };
                }
            }
            return b;
        }

        private StatBinding MakeIntBinding(string label, string[] candidates, ConfigEntry<bool> on, ConfigEntry<float> val)
        {
            var b = new StatBinding { Label = label, IsOn = () => on.Value, FreezeValue = () => val.Value, IsInt = true };
            const BindingFlags flags = BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic;
            foreach (var f in _statsType.GetFields(flags))
            {
                if (f.FieldType != typeof(int)) continue;
                foreach (var c in candidates)
                    if (string.Equals(f.Name, c, StringComparison.OrdinalIgnoreCase)) { b.Field = f; return b; }
            }
            foreach (var f in _statsType.GetFields(flags))
            {
                if (f.FieldType != typeof(int)) continue;
                string n = f.Name.ToLowerInvariant();
                foreach (var c in candidates)
                    if (n.Contains(c)) { b.Field = f; return b; }
            }
            return b;
        }

        private void ApplyStats()
        {
            if (_statsInstance == null || _bindings.Count == 0) return;
            foreach (var b in _bindings)
            {
                if (!b.IsUsable || !b.IsOn()) continue;
                object target = b.TargetResolver != null ? b.TargetResolver() : _statsInstance;
                if (target != null) b.Apply(target);
            }
        }

        private object GetSingleton(Type t)
        {
            const BindingFlags flags = BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic;
            string[] preferred = { "Instance", "instance", "myInstance", "singleton", "Singleton" };
            foreach (var p in t.GetProperties(flags))
            {
                if (p.PropertyType != t || !p.CanRead || p.GetIndexParameters().Length > 0) continue;
                foreach (var name in preferred)
                {
                    if (!string.Equals(p.Name, name, StringComparison.OrdinalIgnoreCase)) continue;
                    try { var v = p.GetValue(null, null); if (v != null) return v; } catch (Exception) { }
                }
            }
            foreach (var f in t.GetFields(flags))
            {
                if (f.FieldType != t) continue;
                foreach (var name in preferred)
                {
                    if (!string.Equals(f.Name, name, StringComparison.OrdinalIgnoreCase)) continue;
                    try { var v = f.GetValue(null); if (v != null) return v; } catch (Exception) { }
                }
            }
            foreach (var f in t.GetFields(flags))
            {
                if (f.FieldType != t) continue;
                try { var v = f.GetValue(null); if (v != null) return v; } catch (Exception) { }
            }
            return null;
        }

        private object GetStatsViaTheForestPlayer()
        {
            Type tfp = FindTypeByName("TheForestPlayer");
            if (tfp == null) return null;
            object v = GetStaticMemberValue(tfp, new[] { "myPlayer", "localPlayer", "player", "Player", "myplayer" });
            return ExtractStats(v);
        }

        private object ExtractStats(object v)
        {
            if (v == null || _statsType == null) return null;
            if (_statsType.IsInstanceOfType(v)) return v;
            var go = v as GameObject;
            if (go != null) return go.GetComponent(_statsType);
            var comp = v as Component;
            if (comp != null && comp.gameObject != null) return comp.gameObject.GetComponent(_statsType);
            return null;
        }

        private object GetStatsViaCameraParents()
        {
            if (_statsType == null) return null;
            Camera cam = Camera.main;
            if (cam == null) return null;
            Transform t = cam.transform;
            for (int i = 0; i < 8 && t != null; i++)
            {
                GameObject go = t.gameObject;
                if (go != null)
                {
                    Component c = go.GetComponent(_statsType);
                    if (c != null) return c;
                }
                t = t.parent;
            }
            return null;
        }

        private static object GetStaticMemberValue(Type t, string[] names)
        {
            const BindingFlags flags = BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic;
            foreach (var f in t.GetFields(flags))
            {
                foreach (var n in names)
                {
                    if (!string.Equals(f.Name, n, StringComparison.OrdinalIgnoreCase)) continue;
                    try { var v = f.GetValue(null); if (v != null) return v; } catch (Exception) { }
                }
            }
            foreach (var p in t.GetProperties(flags))
            {
                if (!p.CanRead || p.GetIndexParameters().Length > 0) continue;
                foreach (var n in names)
                {
                    if (!string.Equals(p.Name, n, StringComparison.OrdinalIgnoreCase)) continue;
                    try { var v = p.GetValue(null, null); if (v != null) return v; } catch (Exception) { }
                }
            }
            return null;
        }

        // ================= add item (selectable by ID) =================
        // Same call the dev-console `additem <id>` makes:
        // LocalPlayer.Inventory.AddItem(itemId, amount, false, false, null)
        private object ResolveInventory()
        {
            if (_inventoryField == null)
            {
                Type lp = FindTypeByName("LocalPlayer");
                if (lp != null)
                    _inventoryField = lp.GetField("Inventory",
                        BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic);
            }
            if (_inventoryField != null)
            {
                try { object inv = _inventoryField.GetValue(null); if (inv != null) return inv; }
                catch (Exception) { }
            }
            // Fallback: PlayerInventory component on the camera parent chain.
            if (_playerInvType == null) _playerInvType = FindTypeByName("PlayerInventory");
            Camera cam = Camera.main;
            if (_playerInvType != null && cam != null)
            {
                Transform t = cam.transform;
                for (int i = 0; i < 8 && t != null; i++)
                {
                    GameObject go = t.gameObject;
                    if (go != null)
                    {
                        Component c = go.GetComponent(_playerInvType);
                        if (c != null) return c;
                    }
                    t = t.parent;
                }
            }
            return null;
        }

        private string ResolveItemName(int id, out bool dbChecked)
        {
            dbChecked = false;
            if (_itemDbType == null) _itemDbType = FindTypeByName("ItemDatabase");
            if (_itemDbType == null) return null;
            if (_itemByIdMethod == null)
                _itemByIdMethod = _itemDbType.GetMethod("ItemById",
                    BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic,
                    null, new[] { typeof(int) }, null);
            if (_itemByIdMethod == null) return null;
            dbChecked = true;
            try
            {
                object item = _itemByIdMethod.Invoke(null, new object[] { id });
                if (item == null) return null;
                FieldInfo nf = item.GetType().GetField("_name",
                    BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic);
                return nf != null ? nf.GetValue(item) as string : null;
            }
            catch (Exception) { return null; }  // invalid ID: ItemById throws
        }

        private int ResolveItemIdByName(string name)
        {
            if (_itemDbType == null) _itemDbType = FindTypeByName("ItemDatabase");
            if (_itemDbType == null) return 0;
            if (_itemIdByNameMethod == null)
                _itemIdByNameMethod = _itemDbType.GetMethod("ItemIdByName",
                    BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic,
                    null, new[] { typeof(string) }, null);
            if (_itemIdByNameMethod == null) return 0;
            try
            {
                object r = _itemIdByNameMethod.Invoke(null, new object[] { name });
                return r is int ? (int)r : 0;  // game returns 0 when the name is not found
            }
            catch (Exception) { return 0; }
        }

        private void AddConfiguredItem()
        {
            int id = _addItemId != null ? _addItemId.Value : 57;
            string cfgName = _addItemName != null ? (_addItemName.Value ?? "").Trim() : "";
            if (cfgName.Length > 0)
            {
                // Name wins over ID when set - same dual behaviour as the
                // dev-console `additem <itemName|itemId>` command.
                int byName = ResolveItemIdByName(cfgName);
                if (byName <= 0)
                {
                    Logger.LogWarning("AddItem: item name '" + cfgName + "' not found in ItemDatabase - "
                        + "check spelling (see https://commands.gg/theforest/items), or clear AddItemName to use AddItemId.");
                    return;
                }
                id = byName;
            }
            int amount = _addItemAmount != null ? _addItemAmount.Value : 0;
            if (amount <= 0) amount = 100000;  // dev-console additem fills to storage cap

            bool dbChecked;
            string itemName = ResolveItemName(id, out dbChecked);
            if (dbChecked && itemName == null)
            {
                Logger.LogWarning("AddItem: ID " + id + " not found in ItemDatabase - pick another ID in config (Items.AddItemId).");
                return;
            }

            object inv = ResolveInventory();
            if (inv == null)
            {
                Logger.LogWarning("AddItem: player inventory not found yet (load into a save first).");
                return;
            }
            if (_addItemMethod == null)
            {
                Type invType = inv.GetType();
                Type propsType = FindTypeByName("ItemProperties");
                foreach (MethodInfo m in invType.GetMethods(BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic))
                {
                    if (m.Name != "AddItem") continue;
                    ParameterInfo[] ps = m.GetParameters();
                    if (ps.Length == 5 && ps[0].ParameterType == typeof(int) && ps[1].ParameterType == typeof(int))
                    {
                        _addItemMethod = m;
                        break;
                    }
                }
                if (_addItemMethod == null && propsType != null)
                {
                    _addItemMethod = invType.GetMethod("AddItem",
                        BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic, null,
                        new[] { typeof(int), typeof(int), typeof(bool), typeof(bool), propsType }, null);
                }
            }
            if (_addItemMethod == null)
            {
                Logger.LogWarning("AddItem: PlayerInventory.AddItem method not found on " + inv.GetType().Name + ".");
                return;
            }
            try
            {
                object result = _addItemMethod.Invoke(inv, new object[] { id, amount, false, false, null });
                bool ok = !(result is bool) || (bool)result;
                Logger.LogInfo(ok
                    ? "Added item '" + (itemName ?? ("#" + id)) + "' x" + amount + " (ID " + id + ")"
                    : "AddItem returned false for ID " + id + " (storage full, or item cannot be added that way).");
            }
            catch (Exception e)
            {
                Logger.LogWarning("AddItem invoke failed for ID " + id + ": " + e.GetType().Name + " " + e.Message);
            }
        }

        // ================= fly =================
        private bool TryResolvePlayerRoot(bool verbose)
        {
            Camera cam = Camera.main;
            if (cam == null) return false;
            if (_charControllerType == null) _charControllerType = FindType("UnityEngine.CharacterController");

            Transform t = cam.transform;
            Transform highest = t;
            Transform rootWithCc = null;
            Component cc = null;
            for (int i = 0; i < 8 && t != null; i++)
            {
                GameObject go = t.gameObject;
                if (go != null && _charControllerType != null)
                {
                    Component c = go.GetComponent(_charControllerType);
                    if (c != null) { rootWithCc = t; cc = c; }
                }
                highest = t;
                t = t.parent;
            }
            _playerRoot = rootWithCc != null ? rootWithCc : highest;
            _charController = cc;
            if (verbose && _playerRoot != null)
            {
                string nm = _playerRoot.gameObject != null ? _playerRoot.gameObject.name : "?";
                Logger.LogInfo("Fly player root: '" + nm + "'" + (_charController != null
                    ? " (CharacterController found, will be disabled while flying)"
                    : " (no CharacterController on the chain - direct transform fly)"));
            }
            return _playerRoot != null;
        }

        private void SetCharControllerEnabled(bool enabled)
        {
            if (_charController == null) return;
            var beh = _charController as Behaviour;  // real UnityEngine.Behaviour at runtime
            if (beh != null) beh.enabled = enabled;
        }

        private void ToggleFly()
        {
            if (!_flyOn)
            {
                if (!TryResolvePlayerRoot(true) || _playerRoot == null)
                {
                    Logger.LogWarning("Fly: could not find the local player (Camera.main chain). "
                        + "Enable Fly after loading into a save, not in the menu.");
                    return;
                }
                SetCharControllerEnabled(false);
                _flyOn = true;
                Logger.LogInfo("Fly ON - Space up, LeftCtrl/C down, WASD/stick moves. F7 to land.");
            }
            else
            {
                _flyOn = false;
                SetCharControllerEnabled(true);
                _playerRoot = null;
                _charController = null;
                Logger.LogInfo("Fly OFF.");
            }
        }

        private void FlyStep()
        {
            if (_playerRoot == null)
            {
                if (!TryResolvePlayerRoot(false)) return;
            }
            float dt = Time.deltaTime;
            if (dt <= 0f) return;

            float vert = Axis("Vertical");
            float horiz = Axis("Horizontal");
            float upDown = 0f;
            if (KeyHeld("Space")) upDown += 1f;
            if (KeyHeld("LeftControl") || KeyHeld("RightControl") || KeyHeld("C")) upDown -= 1f;

            Camera cam = Camera.main;
            Vector3 fwd = cam != null ? cam.transform.forward : Vector3.forward;
            Vector3 right = cam != null ? cam.transform.right : Vector3.right;
            fwd.y = 0f;
            right.y = 0f;
            if (fwd.magnitude > 0.001f) fwd = fwd.normalized;
            if (right.magnitude > 0.001f) right = right.normalized;

            Vector3 move = (right * horiz + fwd * vert + Vector3.up * upDown) * (_flySpeed != null ? _flySpeed.Value : 8f) * dt;
            _playerRoot.position = _playerRoot.position + move;
        }

        // ================= Input via reflection (real KeyCode values) =================
        private void InitInputReflection()
        {
            if (_inputType != null) return;
            _inputType = FindType("UnityEngine.Input");
            if (_inputType == null) return;
            _keyCodeType = _inputType.Assembly.GetType("UnityEngine.KeyCode") ?? FindType("UnityEngine.KeyCode");
            if (_keyCodeType == null) return;
            _getKeyDown = _inputType.GetMethod("GetKeyDown", new[] { _keyCodeType });
            _getKey = _inputType.GetMethod("GetKey", new[] { _keyCodeType });
            _getAxis = _inputType.GetMethod("GetAxis", new[] { typeof(string) });
        }

        private object KeyEnum(string name)
        {
            object cached;
            if (_keyCache.TryGetValue(name, out cached)) return cached;
            if (_keyCodeType == null) return null;
            try { object v = Enum.Parse(_keyCodeType, name); _keyCache[name] = v; return v; }
            catch (Exception) { return null; }
        }

        private bool KeyDown(string name)
        {
            if (_getKeyDown == null) return false;
            object k = KeyEnum(name);
            if (k == null) return false;
            try { return (bool)_getKeyDown.Invoke(null, new[] { k }); } catch (Exception) { return false; }
        }

        private bool KeyHeld(string name)
        {
            if (_getKey == null) return false;
            object k = KeyEnum(name);
            if (k == null) return false;
            try { return (bool)_getKey.Invoke(null, new[] { k }); } catch (Exception) { return false; }
        }

        private float Axis(string name)
        {
            if (_getAxis == null) return 0f;
            try { return (float)_getAxis.Invoke(null, new object[] { name }); } catch (Exception) { return 0f; }
        }

        // ================= type lookup helpers =================
        private static Type FindType(string fullName)
        {
            foreach (var asm in AppDomain.CurrentDomain.GetAssemblies())
            {
                try
                {
                    Type t = asm.GetType(fullName, false);
                    if (t != null) return t;
                }
                catch (Exception) { }
            }
            return null;
        }

        private static Type FindTypeByName(string shortName)
        {
            Type direct = FindType(shortName);
            if (direct != null) return direct;
            foreach (var asm in AppDomain.CurrentDomain.GetAssemblies())
            {
                try
                {
                    foreach (var t in asm.GetTypes())
                        if (string.Equals(t.Name, shortName, StringComparison.Ordinal)) return t;
                }
                catch (ReflectionTypeLoadException e)
                {
                    foreach (var t in e.Types)
                        if (t != null && string.Equals(t.Name, shortName, StringComparison.Ordinal)) return t;
                }
                catch (Exception) { }
            }
            return null;
        }
    }
}
