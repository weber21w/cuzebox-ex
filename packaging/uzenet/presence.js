(() => {
	let busy = false;
	async function request(path, options = {}){
		const response = await fetch(path, {credentials:"same-origin", cache:"no-store",
			signal:AbortSignal.timeout(8000), ...options});
		if(!response.ok) throw new Error(`HTTP ${response.status}`);
		return response.json();
	}
	async function refresh(){
		if(document.hidden || busy) return;
		busy = true;
		try{
			try{
				const me = await request("/api/me");
				await request("/api/presence", {method:"POST", headers:{"X-CSRF-Token":me.csrf_token}});
			}catch{ /* Signed-out visitors can still see public presence. */ }
			const count = document.getElementById("onlineCount");
			const users = document.getElementById("onlineUsers");
			if(!count || !users) return;
			try{
				const data = await request("/api/presence");
				const names = data.users.map(name => {
					const item = document.createElement("li");
					item.textContent = name;
					return item;
				});
				count.textContent = data.count ? `${data.count} online${data.truncated ? " (first 200 shown)" : ""}` : "No users online right now.";
				users.replaceChildren(...names);
			}catch{
				count.textContent = "Online status temporarily unavailable.";
				users.replaceChildren();
			}
		}finally{ busy = false; }
	}
	document.addEventListener("visibilitychange", refresh);
	window.addEventListener("uzenet-presence-changed", refresh);
	refresh();
	setInterval(refresh, 30000);
})();
