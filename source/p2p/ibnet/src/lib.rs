//! C interface used by Iron Brigade Reborn (dinput8.dll): one node per process. Made from Decksplash Revived's dsr_net
//! (same author, MIT): iroh connections + a Nostr match list, with Iron Brigade's own tags so the two games' lists never mix.
//!
//!   int ibr_net_start(const char* config_json)   0 = started
//!   int ibr_net_command(const char* json)        0 = queued
//!   int ibr_net_poll(char* buf, int cap)         next event as UTF-8 JSON: its length, 0 = none,
//!                                                -n = the buffer needs n bytes (the event stays queued)
//!   void ibr_net_stop(void)
//!   int ibr_net_version(void)
pub mod node;
pub mod nostr;

use std::ffi::{c_char, CStr};
use std::sync::Mutex;
use std::thread::JoinHandle;

use node::{Cmd, Config, Events, Node};
use serde_json::{json, Value};
use tokio::sync::mpsc;

struct Running {
    tx: mpsc::UnboundedSender<Cmd>,
    thread: Option<JoinHandle<()>>,
}

static RUNNING: Mutex<Option<Running>> = Mutex::new(None);
static EVENTS: Mutex<Option<Events>> = Mutex::new(None);

pub const VERSION: i32 = 1;

fn events() -> Events {
    let mut e = EVENTS.lock().unwrap();
    if e.is_none() { *e = Some(Events::default()); }
    e.as_ref().unwrap().clone()
}

/// Starts a node on its own thread (Rust API, also used by the tests).
pub fn start_node(cfg: Config, ev: Events) -> Result<(mpsc::UnboundedSender<Cmd>, JoinHandle<()>), String> {
    let (tx, rx) = mpsc::unbounded_channel();
    let (ready_tx, ready_rx) = std::sync::mpsc::channel();
    let thread = std::thread::Builder::new()
        .name("ibr-net".into())
        .spawn(move || {
            let rt = match tokio::runtime::Builder::new_multi_thread().worker_threads(2).enable_all().build() {
                Ok(rt) => rt,
                Err(e) => { let _ = ready_tx.send(Err(e.to_string())); return; }
            };
            rt.block_on(async move {
                match Node::new(cfg, ev).await {
                    Ok(node) => { let _ = ready_tx.send(Ok(())); node.run(rx).await; }
                    Err(e) => { let _ = ready_tx.send(Err(e)); }
                }
            });
            rt.shutdown_timeout(std::time::Duration::from_secs(2));
        })
        .map_err(|e| e.to_string())?;
    match ready_rx.recv() {
        Ok(Ok(())) => Ok((tx, thread)),
        Ok(Err(e)) => { let _ = thread.join(); Err(e) }
        Err(_) => Err("network thread ended".into()),
    }
}

unsafe fn text(p: *const c_char) -> Option<String> {
    if p.is_null() { return None; }
    CStr::from_ptr(p).to_str().ok().map(String::from)
}

#[unsafe(no_mangle)]
pub extern "C" fn ibr_net_version() -> i32 { VERSION }

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ibr_net_start(config: *const c_char) -> i32 {
    let mut running = RUNNING.lock().unwrap();
    if running.is_some() { return 1; }
    let v: Value = text(config).and_then(|s| serde_json::from_str(&s).ok()).unwrap_or(json!({}));
    let cfg = Config::from_json(&v);
    let ev = events();
    match start_node(cfg, ev.clone()) {
        Ok((tx, thread)) => { *running = Some(Running { tx, thread: Some(thread) }); 0 }
        Err(e) => { ev.push(json!({"ev":"error","id":"start","msg":e})); -1 }
    }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ibr_net_command(cmd: *const c_char) -> i32 {
    let ev = events();
    let v: Value = match text(cmd).and_then(|s| serde_json::from_str(&s).ok()) { Some(v) => v, None => return -2 };
    let c = match node::parse_cmd(&v) {
        Ok(c) => c,
        Err(e) => { ev.push(json!({"ev":"error","id":v.get("id").cloned().unwrap_or(Value::Null),"msg":e})); return -3; }
    };
    let running = RUNNING.lock().unwrap();
    match running.as_ref() {
        Some(r) => if r.tx.send(c).is_ok() { 0 } else { -4 },
        None => -1,
    }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ibr_net_poll(buf: *mut u8, cap: i32) -> i32 {
    let ev = events();
    let need = match ev.peek_len() { Some(n) => n, None => return 0 };
    if buf.is_null() || (cap as usize) < need { return -(need as i32); }
    let s = ev.pop().unwrap_or_default();
    std::ptr::copy_nonoverlapping(s.as_ptr(), buf, s.len());
    s.len() as i32
}

#[unsafe(no_mangle)]
pub extern "C" fn ibr_net_stop() {
    let taken = RUNNING.lock().unwrap().take();
    if let Some(mut r) = taken {
        let _ = r.tx.send(Cmd::Stop);
        if let Some(t) = r.thread.take() { let _ = t.join(); }
    }
}

/// 1.9.16: the player (node id) behind a tunnel connection to our match / standby server that comes from 127.0.0.1:port,
/// asked at the moment it's needed: its length; 0 = not a tunnel; -n = the buffer needs n bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ibr_net_tunnel_peer(port: i32, buf: *mut u8, cap: i32) -> i32 {
    if !(1..=65535).contains(&port) { return 0; }
    let p = match node::tunnel_peer(port as u16) { Some(p) => p, None => return 0 };
    if buf.is_null() || (cap as usize) < p.len() { return -(p.len() as i32); }
    std::ptr::copy_nonoverlapping(p.as_ptr(), buf, p.len());
    p.len() as i32
}
