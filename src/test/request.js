// QtV8 · 内嵌 V8 控制台
debugger

ary = []
for (let i = 0; i < 10000; i++) {
    req = new Request()
    ary.push(req)

    req.onloadstart = () => {
        console.log("get request start");
    }
    req.onprogress = (str, size) => {
        console.log("get request get block:", size);
    }
    req.onload = (resp) => {
        console.log("get request response");
    }
    req.onerror = (error) => {
        console.log("get request error info:", error);
    }
    req.onloadend = () => {
        console.log("get request over");
    }

    req.open("get", "https://www.baidu.com/")
    req.send()
}
