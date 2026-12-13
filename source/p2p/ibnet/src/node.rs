//! The network node: one per game.
//!
//! * Connections between players: iroh (QUIC). Two players' games reach each other straight through their routers
//!   when the routers allow it (hole punching, UPnP/NAT-PMP/PCP); otherwise, or until then, the traffic goes through
//!   an iroh relay server over HTTPS (TCP port 443), which works behind carrier-grade NAT and firewalls that only let
//!   web traffic out. The connection switches to the direct path on its own as soon as one works.
//! * The world match list and invite codes: Nostr relays (src/nostr.rs), also over HTTPS port 443.
//! * The game's match server is a plain TCP server on this PC: a joining player's game gets a local TCP port
//!   (127.0.0.1) that leads through the connection to the host's match server ("tunnel"); the host's side opens a
//!   local TCP connection to its match server for every stream that arrives.

use std::collections::{HashMap, HashSet};
use std::net::{IpAddr, Ipv4Addr, SocketAddr};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};

use iroh::endpoint::{presets, Connection, PortmapperConfig};
use iroh::{Endpoint, EndpointAddr, EndpointId, RelayMode, RelayUrl, SecretKey, TransportAddr};
use serde_json::{json, Value};
use sha2::{Digest, Sha256};
use tokio::io::{AsyncReadExt, AsyncWriteExt};
use tokio::net::{TcpListener, TcpStream};
use tokio::sync::{mpsc, watch};

use crate::nostr::{self, FromRelay, Keys, Pool};

pub const ALPN: &[u8] = b"iron-brigade-reborn/tunnel/1";
const REPUBLISH: Duration = Duration::from_secs(50);
const EXPIRES_SECS: u64 = 150;
const SEARCH_SECS: u64 = 10;

// ======================================================================================================================
#[derive(Clone, Debug)]
pub struct Config {
    pub port: u16,
    pub version: String,
    /// iroh relays (empty: the public ones run by n0, the makers of iroh).
    pub relays: Vec<String>,
    /// Nostr relays for the match list (empty: nostr::DEFAULT_RELAYS).
    pub list_relays: Vec<String>,
    /// Finding a node by its id alone through n0's address lookup (DNS / pkarr). Off in the tests.
    pub lookup: bool,
    /// Tests: no direct paths at all, only the relay (like two players behind CGNAT with UDP blocked).
    pub force_relay: bool,
    /// Ask the router for a port (UPnP, NAT-PMP, PCP).
    pub portmap: bool,
    /// Publish this PC's private (LAN) addresses with the match too (tests, LAN parties).
    pub allow_private: bool,
    pub listen_ip: Option<IpAddr>,
    /// Tests: a fixed identity.
    pub seed: u64,
}

impl Config {
    pub fn from_json(v: &Value) -> Config {
        let list = |k: &str| -> Vec<String> {
            v.get(k).and_then(Value::as_array).map(|a| a.iter().filter_map(|x| x.as_str().map(|s| s.trim().to_string())).filter(|s| !s.is_empty()).collect()).unwrap_or_default()
        };
        Config {
            port: v.get("port").and_then(Value::as_u64).unwrap_or(0) as u16,
            version: v.get("version").and_then(Value::as_str).unwrap_or("").to_string(),
            relays: list("relays"),
            list_relays: list("list_relays"),
            lookup: v.get("lookup").and_then(Value::as_bool).unwrap_or(true),
            force_relay: v.get("force_relay").and_then(Value::as_bool).unwrap_or(false),
            portmap: v.get("upnp").and_then(Value::as_bool).unwrap_or(true),
            allow_private: v.get("allow_private").and_then(Value::as_bool).unwrap_or(false),
            listen_ip: v.get("listen_ip").and_then(Value::as_str).and_then(|s| s.parse().ok()),
            seed: v.get("seed").and_then(Value::as_u64).unwrap_or(0),
        }
    }
}

/// Events for the game, as JSON lines (read with ibr_net_poll).
#[derive(Clone, Default)]
pub struct Events(Arc<Mutex<std::collections::VecDeque<String>>>);

impl Events {
    pub fn push(&self, v: Value) {
        let mut q = self.0.lock().unwrap();
        if q.len() > 5000 { q.pop_front(); }
        q.push_back(v.to_string());
    }
    pub fn pop(&self) -> Option<String> { self.0.lock().unwrap().pop_front() }
    pub fn peek_len(&self) -> Option<usize> { self.0.lock().unwrap().front().map(|s| s.len()) }
}

#[derive(Debug)]
pub enum Cmd {
    Host { public: bool, invite: String, info: Value, game_port: u16 },
    Info(Value),
    Unhost,
    Standby { port: u16 },
    Search(String),
    StopSearch,
    FindInvite { id: String, secret: String },
    Join { id: String, peer: String, addrs: Vec<String>, target: u8 },
    CloseTunnel(String),
    Stop,
}

pub fn parse_cmd(v: &Value) -> Result<Cmd, String> {
    let s = |k: &str| v.get(k).and_then(Value::as_str).unwrap_or("").to_string();
    let n = |k: &str| v.get(k).and_then(Value::as_u64).unwrap_or(0);
    match v.get("cmd").and_then(Value::as_str).unwrap_or("") {
        "host" => Ok(Cmd::Host {
            public: v.get("public").and_then(Value::as_bool).unwrap_or(false),
            invite: s("invite"),
            info: v.get("info").cloned().unwrap_or(json!({})),
            game_port: n("game_port") as u16,
        }),
        "info" => Ok(Cmd::Info(v.get("info").cloned().unwrap_or(json!({})))),
        "unhost" => Ok(Cmd::Unhost),
        "standby" => Ok(Cmd::Standby { port: n("port") as u16 }),
        "search" => Ok(Cmd::Search(s("id"))),
        "stop_search" => Ok(Cmd::StopSearch),
        "find_invite" => Ok(Cmd::FindInvite { id: s("id"), secret: s("secret") }),
        "join" => {
            let addrs = v.get("addrs").and_then(Value::as_array).map(|a| a.iter().filter_map(|x| x.as_str().map(String::from)).collect()).unwrap_or_default();
            let peer = s("peer");
            if peer.parse::<EndpointId>().is_err() { return Err(format!("not a player's network id: {}", peer)); }
            Ok(Cmd::Join { id: s("id"), peer, addrs, target: n("target") as u8 })
        }
        "close_tunnel" => Ok(Cmd::CloseTunnel(s("id"))),
        "stop" => Ok(Cmd::Stop),
        other => Err(format!("unknown command {}", other)),
    }
}

fn now() -> u64 { SystemTime::now().duration_since(UNIX_EPOCH).map(|d| d.as_secs()).unwrap_or(0) }

fn is_private(ip: &IpAddr) -> bool {
    match ip {
        IpAddr::V4(a) => a.is_private() || a.is_loopback() || a.is_link_local() || a.is_unspecified() || (a.octets()[0] == 100 && (a.octets()[1] & 0xC0) == 64),
        IpAddr::V6(a) => a.is_loopback() || a.is_unspecified() || (a.segments()[0] & 0xfe00) == 0xfc00 || (a.segments()[0] & 0xffc0) == 0xfe80,
    }
}

/// "https://relay..." → a relay, "1.2.3.4:5" → a direct address.
pub fn parse_addr(s: &str) -> Option<TransportAddr> {
    let s = s.trim();
    if s.starts_with("http://") || s.starts_with("https://") { return s.parse::<RelayUrl>().ok().map(TransportAddr::Relay); }
    s.parse::<SocketAddr>().ok().map(TransportAddr::Ip)
}

fn is_direct(conn: &Connection) -> bool { conn.paths().iter().any(|p| p.is_selected() && p.remote_addr().is_ip()) }

// ======================================================================================================================
#[derive(Default)]
struct Served { game_port: u16, standby_port: u16 }

struct Hosting { public: bool, invite: String, info: Value, dirty: bool, last: Option<Instant>, since: Instant, addressless: bool }

struct Search {
    id: String,
    invite: bool,
    sub: String,
    tag: String,
    sent_to: HashSet<usize>,
    eose: HashSet<usize>,
    seen: HashMap<String, u64>,
    started: Instant,
}

pub struct Node {
    cfg: Config,
    ev: Events,
    ep: Endpoint,
    served: Arc<Mutex<Served>>,
    hosting: Option<Hosting>,
    keys: Keys,
    pool: Pool,
    relay_rx: mpsc::UnboundedReceiver<FromRelay>,
    bootstrapped: bool,
    searches: Vec<Search>,
    next_sub: u32,
    tunnels: HashMap<String, watch::Sender<bool>>,
    my_relay: Option<String>,
    my_ips: Vec<String>,
    last_created: u64,
    host_event: Option<Value>,
    announced: HashSet<usize>,
    refused: HashSet<usize>,
    down_logged: HashSet<usize>,
}

impl Node {
    pub async fn new(cfg: Config, ev: Events) -> Result<Node, String> {
        let secret = if cfg.seed != 0 {
            let h: [u8; 32] = Sha256::digest([b"ibr-node-key".as_slice(), &cfg.seed.to_le_bytes()].concat()).into();
            SecretKey::from_bytes(&h)
        } else { SecretKey::generate() };
        let ep = match bind(&cfg, secret.clone(), true).await {
            Ok(ep) => ep,
            Err(e) if cfg.port != 0 && !cfg.force_relay => {
                ev.push(json!({"ev":"log","msg":format!("port {} can't be used ({}): using another", cfg.port, e)}));
                bind(&cfg, secret, false).await?
            }
            Err(e) => return Err(e),
        };
        let id = ep.id().to_string();
        ev.push(json!({"ev":"started","peer":id}));

        // the host side: every stream on an incoming connection is one TCP connection to the match (or standby) server
        let served = Arc::new(Mutex::new(Served::default()));
        tokio::spawn(accept_loop(ep.clone(), served.clone(), ev.clone()));

        let urls: Vec<String> = if cfg.list_relays.is_empty() { nostr::DEFAULT_RELAYS.iter().map(|s| s.to_string()).collect() } else { cfg.list_relays.clone() };
        let (rtx, relay_rx) = mpsc::unbounded_channel();
        let pool = Pool::start(urls, rtx, ep.dns_resolver().ok().cloned());
        let keys = if cfg.seed != 0 { Keys::from_seed(&cfg.seed.to_le_bytes()) } else { Keys::random() };
        Ok(Node {
            cfg, ev, ep, served, hosting: None, keys, pool, relay_rx, bootstrapped: false, searches: Vec::new(), next_sub: 0,
            tunnels: HashMap::new(), my_relay: None, my_ips: Vec::new(), last_created: 0, host_event: None,
            announced: HashSet::new(), refused: HashSet::new(), down_logged: HashSet::new(),
        })
    }

    fn log(&self, msg: String) { self.ev.push(json!({"ev":"log","msg":msg})); }

    pub async fn run(mut self, mut rx: mpsc::UnboundedReceiver<Cmd>) {
        let mut tick = tokio::time::interval(Duration::from_millis(500));
        loop {
            tokio::select! {
                c = rx.recv() => match c {
                    Some(Cmd::Stop) | None => break,
                    Some(c) => self.handle_cmd(c),
                },
                m = self.relay_rx.recv() => { if let Some(m) = m { self.on_relay(m); } }
                _ = tick.tick() => self.tick(),
            }
        }
        // goodbye: take the match off the list, close the connections
        if self.hosting.is_some() { self.unpublish(); tokio::time::sleep(Duration::from_millis(600)).await; }
        for (_, t) in self.tunnels.drain() { let _ = t.send(true); }
        let _ = tokio::time::timeout(Duration::from_secs(2), self.ep.close()).await;
        self.ev.push(json!({"ev":"stopped"}));
    }

    fn handle_cmd(&mut self, c: Cmd) {
        match c {
            Cmd::Host { public, invite, info, game_port } => {
                self.served.lock().unwrap().game_port = game_port;
                self.hosting = Some(Hosting { public, invite, info, dirty: true, last: None, since: Instant::now(), addressless: false });
                self.ev.push(json!({"ev":"hosting","public":public}));
                self.tick();   // announced now if this node can already be reached (else as soon as it can)
            }
            Cmd::Info(info) => { if let Some(h) = self.hosting.as_mut() { if h.info != info { h.info = info; h.dirty = true; } } }
            Cmd::Unhost => {
                self.served.lock().unwrap().game_port = 0;
                if self.hosting.is_some() { self.unpublish(); }
                self.hosting = None;
            }
            Cmd::Standby { port } => { self.served.lock().unwrap().standby_port = port; }
            Cmd::Search(id) => {
                let tag = nostr::list_tag(&self.cfg.version);
                self.searches.retain(|s| s.invite);   // a new public search replaces the old one
                self.start_search(id, false, tag);
            }
            Cmd::StopSearch => {
                let subs: Vec<String> = self.searches.iter().filter(|s| !s.invite).map(|s| s.sub.clone()).collect();
                for sub in subs { self.finish(&sub); }
            }
            Cmd::FindInvite { id, secret } => {
                let tag = nostr::invite_tag(&self.cfg.version, &secret);
                self.start_search(id, true, tag);
            }
            Cmd::Join { id, peer, addrs, target } => {
                let peer_id: EndpointId = match peer.parse() { Ok(p) => p, Err(_) => { self.ev.push(json!({"ev":"error","id":id,"msg":"not a player's network id"})); return; } };
                let parsed: Vec<TransportAddr> = addrs.iter().filter_map(|a| parse_addr(a)).collect();
                let (stop_tx, stop_rx) = watch::channel(false);
                self.tunnels.insert(id.clone(), stop_tx);
                tokio::spawn(tunnel(self.ep.clone(), id, EndpointAddr::from_parts(peer_id, parsed), target, self.ev.clone(), stop_rx));
            }
            Cmd::CloseTunnel(id) => { if let Some(t) = self.tunnels.remove(&id) { let _ = t.send(true); } }
            Cmd::Stop => {}
        }
    }

    // ---------------- the match list ----------------
    fn start_search(&mut self, id: String, invite: bool, tag: String) {
        self.next_sub += 1;
        let sub = format!("ibr{}", self.next_sub);
        let mut s = Search { id, invite, sub, tag, sent_to: HashSet::new(), eose: HashSet::new(), seen: HashMap::new(), started: Instant::now() };
        let req = self.req(&s);
        for i in 0..self.pool.urls.len() { if self.pool.up[i] { self.pool.send(i, &req); s.sent_to.insert(i); } }
        self.searches.push(s);
    }

    fn req(&self, s: &Search) -> Value {
        json!(["REQ", s.sub, { "kinds": [nostr::KIND], "#t": [s.tag], "since": now().saturating_sub(EXPIRES_SECS + 300), "limit": 300 }])
    }

    fn finish(&mut self, sub: &str) {
        let Some(pos) = self.searches.iter().position(|s| s.sub == sub) else { return };
        let s = self.searches.remove(pos);
        self.pool.send_all(&json!(["CLOSE", s.sub]));
        self.ev.push(json!({"ev": if s.invite {"invite_done"} else {"search_done"}, "search": s.id, "hosts": s.seen.len()}));
    }

    fn on_event(&mut self, sub: &str, e: &Value) {
        let me = self.ep.id().to_string();
        let version = self.cfg.version.clone();
        let Some(s) = self.searches.iter_mut().find(|s| s.sub == sub) else { return };
        if e.get("kind").and_then(Value::as_u64) != Some(nostr::KIND) || !nostr::has_tag(e, "t", &s.tag) { return; }
        let t = now();
        let created = e.get("created_at").and_then(Value::as_u64).unwrap_or(0);
        if created + EXPIRES_SECS + 180 < t { return; }
        if let Some(x) = nostr::tag(e, "expiration").and_then(|x| x.parse::<u64>().ok()) { if x + 30 < t { return; } }
        if !nostr::verify(e) { return; }
        let Some(c) = e.get("content").and_then(Value::as_str).and_then(|c| serde_json::from_str::<Value>(c).ok()) else { return };
        if c.get("v").and_then(Value::as_str) != Some(version.as_str()) || c.get("closed").and_then(Value::as_bool) == Some(true) { return; }
        let Some(node) = c.get("node").and_then(Value::as_str) else { return };
        if node.parse::<EndpointId>().is_err() || node == me { return; }
        if s.seen.get(node).map(|c| *c >= created).unwrap_or(false) { return; }
        s.seen.insert(node.to_string(), created);
        let mut addrs: Vec<Value> = Vec::new();
        if let Some(r) = c.get("relay").and_then(Value::as_str) { addrs.push(json!(r)); }
        if let Some(a) = c.get("addrs").and_then(Value::as_array) { for x in a { if x.as_str().and_then(parse_addr).is_some() { addrs.push(x.clone()); } } }
        let info = c.get("info").cloned().filter(Value::is_object).unwrap_or(json!({}));
        self.ev.push(json!({"ev": if s.invite {"invite_found"} else {"match"}, "search": s.id, "peer": node, "addrs": addrs, "info": info}));
    }

    fn publish(&mut self) {
        let Some(h) = self.hosting.as_mut() else { return };
        h.dirty = false;
        h.last = Some(Instant::now());
        h.addressless = self.my_relay.is_none() && self.my_ips.is_empty();
        let mut tags = vec![json!(["d", nostr::D_TAG])];
        if h.public { tags.push(json!(["t", nostr::list_tag(&self.cfg.version)])); }
        if !h.invite.trim().is_empty() { tags.push(json!(["t", nostr::invite_tag(&self.cfg.version, &h.invite)])); }
        let created = now().max(self.last_created + 1);
        self.last_created = created;
        tags.push(json!(["expiration", (created + EXPIRES_SECS).to_string()]));
        tags.push(json!(["client", "iron-brigade-reborn"]));
        let content = json!({ "v": self.cfg.version, "node": self.ep.id().to_string(), "relay": self.my_relay, "addrs": self.my_ips, "info": h.info });
        let ev = self.keys.sign(created, nostr::KIND, Value::Array(tags), &content.to_string());
        self.pool.send_all(&json!(["EVENT", ev]));
        self.host_event = Some(ev);
    }

    /// Replaces the match's event with one that isn't on any list (and asks the relays to delete it).
    fn unpublish(&mut self) {
        let created = now().max(self.last_created + 1);
        self.last_created = created;
        let tags = json!([["d", nostr::D_TAG], ["expiration", (created + 60).to_string()]]);
        let closed = self.keys.sign(created, nostr::KIND, tags, &json!({"v": self.cfg.version, "closed": true}).to_string());
        self.pool.send_all(&json!(["EVENT", closed]));
        let del = self.keys.sign(created, 5, json!([["a", format!("{}:{}:{}", nostr::KIND, self.keys.pubkey, nostr::D_TAG)]]), "match closed");
        self.pool.send_all(&json!(["EVENT", del]));
        self.host_event = None;
    }

    fn on_relay(&mut self, m: FromRelay) {
        match m {
            FromRelay::Up(i) => {
                self.pool.up[i] = true;
                self.down_logged.remove(&i);
                if !self.bootstrapped {
                    self.bootstrapped = true;
                    self.ev.push(json!({"ev":"bootstrapped","peers":self.pool.connected(),"relays":self.pool.urls.len()}));
                }
                if let Some(e) = self.host_event.clone() { self.pool.send(i, &json!(["EVENT", e])); }
                let reqs: Vec<Value> = self.searches.iter().filter(|s| !s.sent_to.contains(&i)).map(|s| self.req(s)).collect();
                for r in reqs { self.pool.send(i, &r); }
                for s in self.searches.iter_mut() { s.sent_to.insert(i); }
            }
            FromRelay::Down(i, why) => {
                let was = self.pool.up[i];
                self.pool.up[i] = false;
                for s in self.searches.iter_mut() { s.sent_to.remove(&i); s.eose.remove(&i); }
                if was || self.down_logged.insert(i) { self.log(format!("match list relay {} unreachable: {}", self.pool.urls[i], why)); }
            }
            FromRelay::Msg(i, v) => {
                let a = v.as_array().cloned().unwrap_or_default();
                match a.first().and_then(Value::as_str).unwrap_or("") {
                    "EVENT" if a.len() >= 3 => { let sub = a[1].as_str().unwrap_or("").to_string(); self.on_event(&sub, &a[2]); }
                    "EOSE" | "CLOSED" if a.len() >= 2 => {
                        let sub = a[1].as_str().unwrap_or("");
                        if let Some(s) = self.searches.iter_mut().find(|s| s.sub == sub) { s.eose.insert(i); }
                    }
                    "OK" if a.len() >= 3 => {
                        let id = a[1].as_str().unwrap_or("");
                        let ok = a[2].as_bool().unwrap_or(false);
                        let mine = self.host_event.as_ref().and_then(|e| e.get("id")).and_then(Value::as_str) == Some(id);
                        if mine && ok && self.announced.insert(i) && self.announced.len() == 1 { self.ev.push(json!({"ev":"announced"})); }
                        if mine && !ok && self.refused.insert(i) {
                            self.log(format!("match list relay {} didn't take the match: {}", self.pool.urls[i], a.get(3).and_then(Value::as_str).unwrap_or("")));
                        }
                    }
                    _ => {}
                }
            }
        }
    }

    fn tick(&mut self) {
        // this node's addresses (relay, direct): tell the game, and the match list if they changed
        let addr = self.ep.addr();
        let relay = addr.relay_urls().next().map(|u| u.to_string());
        let mut ips: Vec<String> = addr.ip_addrs().filter(|a| self.cfg.allow_private || !is_private(&a.ip())).map(|a| a.to_string()).collect();
        ips.sort();
        let mut changed = false;
        if relay != self.my_relay {
            if let Some(old) = &self.my_relay { self.ev.push(json!({"ev":"relay_closed","addr":old})); }
            if let Some(r) = &relay { self.ev.push(json!({"ev":"relay_listen","addr":r})); }
            self.my_relay = relay;
            changed = true;
        }
        if ips != self.my_ips {
            for a in ips.iter().filter(|a| !self.my_ips.contains(a)) { self.ev.push(json!({"ev":"external","addr":a})); }
            self.my_ips = ips;
            changed = true;
        }
        if let Some(h) = self.hosting.as_mut() { if changed { h.dirty = true; } }
        // (an announcement nobody could connect to is no use: wait a few seconds for this node's relay or addresses)
        let reachable = self.my_relay.is_some() || !self.my_ips.is_empty();
        let due = match &self.hosting {
            Some(h) if !reachable && h.since.elapsed() < Duration::from_secs(8) => false,
            Some(h) => match h.last {
                None => true,
                Some(t) => t.elapsed() >= REPUBLISH || (h.dirty && (h.addressless || t.elapsed() >= Duration::from_secs(2))),
            },
            None => false,
        };
        if due { self.publish(); }

        // searches end when every relay that's up has answered, or after a while
        let up: HashSet<usize> = (0..self.pool.urls.len()).filter(|i| self.pool.up[*i]).collect();
        let finished: Vec<String> = self.searches.iter().filter(|s| {
            let secs = s.started.elapsed().as_secs_f32();
            let all = !up.is_empty() && up.iter().all(|i| s.eose.contains(i));
            (all && secs >= 1.5) || secs >= SEARCH_SECS as f32 + if up.is_empty() { 5.0 } else { 0.0 }
        }).map(|s| s.sub.clone()).collect();
        for sub in finished { self.finish(&sub); }
    }
}

async fn bind(cfg: &Config, secret: SecretKey, with_port: bool) -> Result<Endpoint, String> {
    let mut b = if cfg.lookup { Endpoint::builder(presets::N0) } else { Endpoint::builder(presets::Minimal) };
    b = b.alpns(vec![ALPN.to_vec()]).secret_key(secret);
    if !cfg.relays.is_empty() {
        let urls: Vec<RelayUrl> = cfg.relays.iter().filter_map(|u| u.parse().ok()).collect();
        if urls.is_empty() { return Err("no usable relay address in the settings".into()); }
        b = b.relay_mode(RelayMode::Custom(urls.into_iter().collect()));
    } else if !cfg.lookup {
        b = b.relay_mode(RelayMode::Default);
    }
    if cfg.force_relay {
        b = b.clear_ip_transports();
    } else if cfg.listen_ip.is_some() || (with_port && cfg.port != 0) {
        let ip = cfg.listen_ip.unwrap_or(IpAddr::V4(Ipv4Addr::UNSPECIFIED));
        b = b.bind_addr(SocketAddr::new(ip, if with_port { cfg.port } else { 0 })).map_err(|e| e.to_string())?;
    }
    if !cfg.portmap { b = b.portmapper_config(PortmapperConfig::Disabled); }
    b.bind().await.map_err(|e| e.to_string())
}

// ======================================================================================================================
// the host's side: streams arriving on incoming connections

async fn accept_loop(ep: Endpoint, served: Arc<Mutex<Served>>, ev: Events) {
    while let Some(incoming) = ep.accept().await {
        let served = served.clone();
        let ev = ev.clone();
        tokio::spawn(async move {
            let conn = match incoming.await { Ok(c) => c, Err(e) => { ev.push(json!({"ev":"log","msg":format!("a connection attempt failed: {}", e)})); return; } };
            let peer = conn.remote_id().to_string();
            loop {
                match conn.accept_bi().await {
                    Ok((send, recv)) => { tokio::spawn(serve_stream(send, recv, peer.clone(), served.clone(), ev.clone())); }
                    Err(_) => break,
                }
            }
        });
    }
}

/// Tunnel connections to our match / standby server, by their local port: which player (node id) is behind each one.
/// Recorded before any of the player's data is passed on, so the server can always tell who it is when the first message
/// arrives (ibr_net_tunnel_peer). 1.9.16: the game used to learn this only from the "tunnel_in" event, which it collects
/// on its own schedule - sometimes after the player's first message, so the connection looked like a local one.
static TUNNEL_IN: Mutex<Option<HashMap<u16, String>>> = Mutex::new(None);

pub fn tunnel_peer(local_port: u16) -> Option<String> {
    TUNNEL_IN.lock().unwrap().as_ref().and_then(|m| m.get(&local_port).cloned())
}

async fn serve_stream(mut send: iroh::endpoint::SendStream, mut recv: iroh::endpoint::RecvStream, peer: String, served: Arc<Mutex<Served>>, ev: Events) {
    let mut target = [0u8; 1];
    if tokio::time::timeout(Duration::from_secs(15), recv.read_exact(&mut target)).await.ok().and_then(|r| r.ok()).is_none() { return; }
    let port = { let s = served.lock().unwrap(); if target[0] == 1 { s.standby_port } else { s.game_port } };
    if port == 0 { let _ = send.finish(); return; }
    let mut tcp = match TcpStream::connect((Ipv4Addr::LOCALHOST, port)).await {
        Ok(t) => t,
        Err(e) => { ev.push(json!({"ev":"log","msg":format!("couldn't open the local server on port {}: {}", port, e)})); let _ = send.finish(); return; }
    };
    let _ = tcp.set_nodelay(true);
    let local_port = tcp.local_addr().map(|a| a.port()).unwrap_or(0);
    TUNNEL_IN.lock().unwrap().get_or_insert_with(HashMap::new).insert(local_port, peer.clone());
    // forgotten when the tunnel ends, also if the node stops in the middle of it (the task is dropped)
    struct Forget(u16, String);
    impl Drop for Forget {
        fn drop(&mut self) { if let Some(m) = TUNNEL_IN.lock().unwrap().as_mut() { if m.get(&self.0) == Some(&self.1) { m.remove(&self.0); } } }
    }
    let _forget = Forget(local_port, peer.clone());
    ev.push(json!({"ev":"tunnel_in","peer":peer,"target":target[0],"local_port":local_port}));
    pipe(&mut tcp, &mut send, &mut recv).await;
    ev.push(json!({"ev":"tunnel_in_closed","peer":peer,"local_port":local_port}));
}

/// Copies both ways until either side ends.
async fn pipe(tcp: &mut TcpStream, send: &mut iroh::endpoint::SendStream, recv: &mut iroh::endpoint::RecvStream) {
    let (mut tr, mut tw) = tcp.split();
    let up = async {
        let mut buf = vec![0u8; 16 * 1024];
        loop {
            match tr.read(&mut buf).await {
                Ok(0) | Err(_) => break,
                Ok(n) => { if send.write_all(&buf[..n]).await.is_err() { break; } }
            }
        }
        let _ = send.finish();
    };
    let down = async {
        let mut buf = vec![0u8; 16 * 1024];
        loop {
            match recv.read(&mut buf).await {
                Ok(Some(n)) => { if tw.write_all(&buf[..n]).await.is_err() { break; } }
                Ok(None) | Err(_) => break,
            }
        }
        let _ = tw.shutdown().await;
    };
    tokio::select! { _ = up => {}, _ = down => {} }
}

// ======================================================================================================================
// the joining side: a local port that leads to the host

async fn connect(ep: &Endpoint, addr: &EndpointAddr) -> Result<Connection, String> {
    match tokio::time::timeout(Duration::from_secs(30), ep.connect(addr.clone(), ALPN)).await {
        Ok(Ok(c)) => Ok(c),
        Ok(Err(e)) => Err(format!("couldn't reach the player: {}", e)),
        Err(_) => Err("couldn't reach the player (timed out)".into()),
    }
}

async fn tunnel(ep: Endpoint, id: String, addr: EndpointAddr, target: u8, ev: Events, mut stop: watch::Receiver<bool>) {
    let peer = addr.id.to_string();
    let mut conn = match connect(&ep, &addr).await {
        Ok(c) => c,
        Err(e) => { ev.push(json!({"ev":"error","id":id,"msg":e})); return; }
    };
    let listener = match TcpListener::bind((Ipv4Addr::LOCALHOST, 0)).await {
        Ok(l) => l,
        Err(e) => { ev.push(json!({"ev":"error","id":id,"msg":format!("local port: {}", e)})); return; }
    };
    let port = listener.local_addr().map(|a| a.port()).unwrap_or(0);
    ev.push(json!({"ev":"tunnel","id":id,"port":port,"peer":peer,"direct":is_direct(&conn)}));
    watch_paths(conn.clone(), peer.clone(), ev.clone());
    loop {
        tokio::select! {
            a = listener.accept() => {
                let Ok((mut tcp, _)) = a else { continue };
                let _ = tcp.set_nodelay(true);
                let mut opened = conn.open_bi().await;
                if opened.is_err() {
                    // the connection dropped (network change, the host's PC slept): once more from the start
                    match connect(&ep, &addr).await {
                        Ok(c) => { conn = c; watch_paths(conn.clone(), peer.clone(), ev.clone()); opened = conn.open_bi().await; }
                        Err(e) => { ev.push(json!({"ev":"log","msg":e})); continue; }
                    }
                }
                let Ok((mut send, mut recv)) = opened else { continue };
                tokio::spawn(async move {
                    if send.write_all(&[target]).await.is_err() { return; }
                    pipe(&mut tcp, &mut send, &mut recv).await;
                });
            }
            _ = stop.changed() => break,
        }
    }
    conn.close(0u32.into(), b"done");
}

/// Tells the game when the connection goes direct (or back through the relay).
fn watch_paths(conn: Connection, peer: String, ev: Events) {
    tokio::spawn(async move {
        use futures::StreamExt;
        let mut was: Option<bool> = None;
        let mut s = conn.paths_stream();
        while let Some(list) = s.next().await {
            let direct = list.iter().any(|p| p.is_selected() && p.remote_addr().is_ip());
            if was != Some(direct) {
                if was.is_some() || direct { ev.push(json!({"ev":"holepunch","peer":peer,"ok":direct})); }
                was = Some(direct);
            }
        }
    });
}
