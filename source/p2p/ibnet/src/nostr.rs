//! The world match list on public Nostr relays (NIP-01 over WebSockets; TLS on port 443 like any web site).
//!
//! A host publishes one replaceable event (kind 30078, NIP-78 "application data", one per node key) tagged with the
//! game version's list tag (public matches) and its invite code's tag. Players ask the relays for events with those tags.
//! Events carry an expiration (NIP-40) and are refreshed every minute, so a host that vanished drops off the list within
//! a few minutes even if it couldn't say goodbye; a host that stops hosting replaces its event with one without tags.
//! Several independent relays are used at once: any one of them answering is enough.

use std::sync::{Arc, OnceLock};
use std::time::Duration;

use futures::{SinkExt, StreamExt};
use k256::schnorr::{Signature, SigningKey, VerifyingKey};
use serde_json::{json, Value};
use sha2::{Digest, Sha256};
use tokio::sync::mpsc;
use tokio_tungstenite::tungstenite::Message;

pub const KIND: u64 = 30078;
pub const D_TAG: &str = "iron-brigade-reborn";

/// The relays used when the settings don't name any (free public relays run by different people).
pub const DEFAULT_RELAYS: &[&str] = &[
    "wss://relay.damus.io",
    "wss://nos.lol",
    "wss://relay.primal.net",
    "wss://nostr.mom",
    "wss://relay.nostr.bg",
    "wss://offchain.pub",
];

fn short_hash(s: &str) -> String { hex::encode(&Sha256::digest(s.as_bytes())[..12]) }

/// The tag every public match of this game version carries.
pub fn list_tag(version: &str) -> String { format!("ibr-pub-{}", short_hash(&format!("iron-brigade-reborn|{}", version))) }

/// The tag a match carries for its invite code (hashed: the code itself isn't published).
pub fn invite_tag(version: &str, secret: &str) -> String {
    format!("ibr-inv-{}", short_hash(&format!("iron-brigade-reborn|{}|{}", version, secret.trim().to_uppercase())))
}

/// A Nostr identity (secp256k1, BIP-340 Schnorr signatures). A new one for every start of the game.
pub struct Keys { sk: SigningKey, pub pubkey: String }

impl Keys {
    pub fn random() -> Keys { Keys::from_signing(SigningKey::random(&mut rand::rngs::OsRng)) }

    /// Tests: a fixed identity.
    pub fn from_seed(seed: &[u8]) -> Keys {
        let mut n = 0u32;
        loop {
            let mut h = Sha256::new();
            h.update(b"ibr-nostr-key");
            h.update(seed);
            h.update(n.to_le_bytes());
            if let Ok(sk) = SigningKey::from_bytes(&h.finalize()) { return Keys::from_signing(sk); }
            n += 1;
        }
    }

    fn from_signing(sk: SigningKey) -> Keys {
        let pubkey = hex::encode(sk.verifying_key().to_bytes());
        Keys { sk, pubkey }
    }

    /// A signed event (NIP-01).
    pub fn sign(&self, created_at: u64, kind: u64, tags: Value, content: &str) -> Value {
        let id = event_id(&self.pubkey, created_at, kind, &tags, content);
        let aux: [u8; 32] = rand::random();
        let sig = self.sk.sign_raw(&id, &aux).expect("schnorr signing");
        json!({
            "id": hex::encode(id), "pubkey": self.pubkey, "created_at": created_at, "kind": kind,
            "tags": tags, "content": content, "sig": hex::encode(sig.to_bytes()),
        })
    }
}

/// The event id: sha256 of [0, pubkey, created_at, kind, tags, content] serialised without spaces (NIP-01).
pub fn event_id(pubkey: &str, created_at: u64, kind: u64, tags: &Value, content: &str) -> [u8; 32] {
    let text = serde_json::to_string(&json!([0, pubkey, created_at, kind, tags, content])).unwrap_or_default();
    Sha256::digest(text.as_bytes()).into()
}

/// Is the event's id right and its signature by its pubkey?
pub fn verify(ev: &Value) -> bool {
    let (Some(id), Some(pubkey), Some(created_at), Some(kind), Some(tags), Some(content), Some(sig)) = (
        ev.get("id").and_then(Value::as_str), ev.get("pubkey").and_then(Value::as_str), ev.get("created_at").and_then(Value::as_u64),
        ev.get("kind").and_then(Value::as_u64), ev.get("tags"), ev.get("content").and_then(Value::as_str), ev.get("sig").and_then(Value::as_str),
    ) else { return false };
    let want = event_id(pubkey, created_at, kind, tags, content);
    if hex::encode(want) != id.to_lowercase() { return false; }
    let (Ok(pk), Ok(sig)) = (hex::decode(pubkey), hex::decode(sig)) else { return false };
    let (Ok(vk), Ok(sig)) = (VerifyingKey::from_bytes(&pk), Signature::try_from(sig.as_slice())) else { return false };
    vk.verify_raw(&want, &sig).is_ok()
}

/// The value of the first tag with this name.
pub fn tag<'a>(ev: &'a Value, name: &str) -> Option<&'a str> {
    ev.get("tags")?.as_array()?.iter().find_map(|t| {
        let a = t.as_array()?;
        if a.first()?.as_str()? == name { a.get(1)?.as_str() } else { None }
    })
}

/// Does the event carry the tag name=value?
pub fn has_tag(ev: &Value, name: &str, value: &str) -> bool {
    ev.get("tags").and_then(Value::as_array).map(|tags| tags.iter().any(|t| {
        t.as_array().map(|a| a.first().and_then(Value::as_str) == Some(name) && a.get(1).and_then(Value::as_str) == Some(value)).unwrap_or(false)
    })).unwrap_or(false)
}

// ======================================================================================================================
// the connections to the relays

pub enum FromRelay {
    Up(usize),
    Down(usize, String),
    Msg(usize, Value),
}

/// One background task per relay, each reconnecting on its own (with a growing pause) for as long as the node runs.
pub struct Pool {
    pub urls: Vec<String>,
    tx: Vec<mpsc::UnboundedSender<String>>,
    pub up: Vec<bool>,
}

impl Pool {
    pub fn start(urls: Vec<String>, out: mpsc::UnboundedSender<FromRelay>, dns: Option<iroh::dns::DnsResolver>) -> Pool {
        let mut tx = Vec::new();
        for (i, url) in urls.iter().enumerate() {
            let (t, r) = mpsc::unbounded_channel();
            tx.push(t);
            tokio::spawn(relay_task(i, url.clone(), r, out.clone(), dns.clone()));
        }
        let up = vec![false; urls.len()];
        Pool { urls, tx, up }
    }

    pub fn send(&self, i: usize, msg: &Value) {
        if self.up.get(i).copied().unwrap_or(false) { let _ = self.tx[i].send(msg.to_string()); }
    }

    pub fn send_all(&self, msg: &Value) { for i in 0..self.tx.len() { self.send(i, msg); } }

    pub fn connected(&self) -> usize { self.up.iter().filter(|u| **u).count() }
}

#[allow(deprecated)]   // ring without post-quantum key exchange: fine for reading a public match list
fn tls_config() -> Arc<rustls::ClientConfig> {
    static CFG: OnceLock<Arc<rustls::ClientConfig>> = OnceLock::new();
    CFG.get_or_init(|| {
        let roots = trusted_roots();   // the computer's certificates too (antivirus HTTPS scanning, company proxies)
        let cfg = rustls::ClientConfig::builder_with_provider(Arc::new(rustls::crypto::ring::default_provider()))
            .with_safe_default_protocol_versions()
            .expect("TLS versions")
            .with_root_certificates(roots)
            .with_no_client_auth();
        Arc::new(cfg)
    }).clone()
}

type Ws = tokio_tungstenite::WebSocketStream<tokio_tungstenite::MaybeTlsStream<tokio::net::TcpStream>>;

// The relay's name is looked up with iroh's own DNS resolver, as iroh's relays are, and each address is tried in turn
// (IPv4 first) so a failure names the address that refused.
async fn connect(url: &str, dns: &Option<iroh::dns::DnsResolver>) -> Result<Ws, String> {
    let tls = url.starts_with("wss://");
    let connector = if tls { tokio_tungstenite::Connector::Rustls(tls_config()) } else { tokio_tungstenite::Connector::Plain };
    let Some(dns) = dns else {
        let (ws, _) = tokio_tungstenite::connect_async_tls_with_config(url, None, true, Some(connector)).await.map_err(|e| e.to_string())?;
        return Ok(ws);
    };
    let rest = url.split("://").nth(1).unwrap_or("");
    let hostport = rest.split('/').next().unwrap_or("");
    let (host, port) = match hostport.rsplit_once(':') { Some((h, p)) if p.parse::<u16>().is_ok() => (h.to_string(), p.parse::<u16>().unwrap()), _ => (hostport.to_string(), if tls { 443 } else { 80 }) };
    let ips: Vec<std::net::IpAddr> = match host.parse::<std::net::IpAddr>() {
        Ok(ip) => vec![ip],
        Err(_) => dns.lookup_ipv4_ipv6(host.clone(), Duration::from_secs(5)).await.map_err(|e| format!("looking up {}: {}", host, e))?.collect(),
    };
    let mut last = format!("no address for {}", host);
    for ip in ips.iter().filter(|i| i.is_ipv4()).chain(ips.iter().filter(|i| i.is_ipv6())) {
        match tokio::time::timeout(Duration::from_secs(6), tokio::net::TcpStream::connect((*ip, port))).await {
            Ok(Ok(stream)) => {
                let _ = stream.set_nodelay(true);
                let (ws, _) = tokio_tungstenite::client_async_tls_with_config(url, stream, None, Some(connector)).await.map_err(|e| e.to_string())?;
                return Ok(ws);
            }
            Ok(Err(e)) => last = format!("{} ({}): {}", host, ip, e),
            Err(_) => last = format!("{} ({}): timed out", host, ip),
        }
    }
    Err(last)
}

async fn relay_task(i: usize, url: String, mut rx: mpsc::UnboundedReceiver<String>, out: mpsc::UnboundedSender<FromRelay>, dns: Option<iroh::dns::DnsResolver>) {
    let mut pause = 2u64;
    let mut told_down = false;
    loop {
        // what was queued while the relay was down is out of date (the node sends everything again when it's back)
        loop {
            match rx.try_recv() {
                Ok(_) => continue,
                Err(mpsc::error::TryRecvError::Empty) => break,
                Err(mpsc::error::TryRecvError::Disconnected) => return,
            }
        }
        match tokio::time::timeout(Duration::from_secs(12), connect(&url, &dns)).await {
            Ok(Ok(ws)) => {
                pause = 2;
                told_down = false;
                if out.send(FromRelay::Up(i)).is_err() { return; }
                let (mut w, mut r) = ws.split();
                let mut ping = tokio::time::interval(Duration::from_secs(25));
                ping.tick().await;
                let reason = loop {
                    tokio::select! {
                        m = rx.recv() => match m {
                            Some(t) => { if let Err(e) = w.send(Message::Text(t.into())).await { break e.to_string(); } }
                            None => { let _ = w.close().await; return; }
                        },
                        m = r.next() => match m {
                            Some(Ok(Message::Text(t))) => {
                                if let Ok(v) = serde_json::from_str::<Value>(t.as_str()) { if out.send(FromRelay::Msg(i, v)).is_err() { return; } }
                            }
                            Some(Ok(Message::Ping(p))) => { let _ = w.send(Message::Pong(p)).await; }
                            Some(Ok(Message::Close(_))) | None => break "the relay closed the connection".to_string(),
                            Some(Err(e)) => break e.to_string(),
                            _ => {}
                        },
                        _ = ping.tick() => { if let Err(e) = w.send(Message::Ping(Vec::new().into())).await { break e.to_string(); } }
                    }
                };
                if out.send(FromRelay::Down(i, reason)).is_err() { return; }
            }
            Ok(Err(e)) => { if !told_down { told_down = true; if out.send(FromRelay::Down(i, e)).is_err() { return; } } }
            Err(_) => { if !told_down { told_down = true; if out.send(FromRelay::Down(i, "timed out".into())).is_err() { return; } } }
        }
        tokio::select! {
            _ = tokio::time::sleep(Duration::from_secs(pause)) => {}
            _ = closed(&mut rx) => return,
        }
        pause = (pause * 2).min(60);
    }
}

/// Waits until the node drops its end (messages arriving meanwhile are dropped: the relay is down).
async fn closed(rx: &mut mpsc::UnboundedReceiver<String>) {
    while rx.recv().await.is_some() {}
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn signs_and_verifies() {
        let k = Keys::from_seed(b"t");
        let ev = k.sign(1700000000, KIND, json!([["d", D_TAG], ["t", "x"]]), "{\"a\":\"é\\n\"}");
        assert!(verify(&ev));
        let mut bad = ev.clone();
        bad["content"] = json!("changed");
        assert!(!verify(&bad));
        assert_eq!(tag(&ev, "d"), Some(D_TAG));
        assert!(has_tag(&ev, "t", "x") && !has_tag(&ev, "t", "y"));
    }

    #[test]
    fn known_vector() {
        // NIP-01 id of a fixed event (computed independently with Python's hashlib/json)
        let id = event_id("79be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798", 1, 1, &json!([]), "hi");
        assert_eq!(hex::encode(id), "3c478c63ec72c54b24282c844309f40de8679582c6675480b29a6d6aceded473");
    }

    #[test]
    fn bip340_vector_0() {
        // BIP-340 test vector 0: the signatures Nostr relays check are plain BIP-340 Schnorr signatures
        let mut sk = [0u8; 32]; sk[31] = 3;
        let sk = SigningKey::from_bytes(&sk).unwrap();
        assert_eq!(hex::encode(sk.verifying_key().to_bytes()).to_uppercase(), "F9308A019258C31049344F85F89D5229B531C845836F99B08601F113BCE036F9");
        let sig = sk.sign_raw(&[0u8; 32], &[0u8; 32]).unwrap();
        assert_eq!(hex::encode(sig.to_bytes()).to_uppercase(),
            "E907831F80848D1069A5371B402410364BDF1C5F8307B0084C55F1CE2DCA821525F66A4A85EA8B71E482A74F382D2CE5EBEEE8FDB2172F477DF4900D310536C0");
    }

    #[test]
    fn tags_differ_by_version_and_code() {
        assert_ne!(list_tag("1.9.11+a"), list_tag("1.9.11+b"));
        assert_eq!(invite_tag("v", "abc"), invite_tag("v", " ABC "));
        assert_ne!(invite_tag("v", "abc"), invite_tag("v", "abd"));
    }
}

/// The certificates the relays' HTTPS is checked against: the built-in list and the ones this computer trusts.
pub fn trusted_roots() -> rustls::RootCertStore {
    static NATIVE: std::sync::OnceLock<Vec<rustls::pki_types::CertificateDer<'static>>> = std::sync::OnceLock::new();
    let mut roots = rustls::RootCertStore { roots: webpki_roots::TLS_SERVER_ROOTS.to_vec() };
    let native = NATIVE.get_or_init(|| rustls_native_certs::load_native_certs().certs);
    let _ = roots.add_parsable_certificates(native.iter().cloned());
    roots
}
