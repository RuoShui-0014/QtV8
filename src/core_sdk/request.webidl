dictionary HttpResponse {
    long status_code;
    string body;
    string status_text;
    boolean success;
    string error_message;
    string effective_url;
};
// XMLHttpRequest 风格的请求对象：
//   * open() / send() / abort() 与 XHR 一致；
//   * 事件顺序：onloadstart → (onprogress*) → onload | onerror | ontimeout |
//     onabort → onloadend（loadend 必定最后触发）；
//   * readyState 按 XHR 语义在 0/1/2/3/4 之间迁移，并触发 onreadystatechange；
//   * 额外保留 onload(resp) 的 HttpResponse 字典参数，方便直接取响应信息。
[Exposed=Dao]
interface Request {
    [CallWith=ScriptState]
    constructor();
    // XMLHttpRequest.readyState 常量
    const unsigned short UNSENT = 0;
    const unsigned short OPENED = 1;
    const unsigned short HEADERS_RECEIVED = 2;
    const unsigned short LOADING = 3;
    const unsigned short DONE = 4;
    // XHR 状态
    readonly attribute unsigned short readyState;
    readonly attribute long status;
    readonly attribute string statusText;
    readonly attribute string responseText;
    readonly attribute string responseURL;
    // 请求超时（毫秒）；0 表示不超时
    attribute unsigned long timeout;
    // 事件回调
    attribute RequestCallback onreadystatechange;
    attribute RequestCallback onabort;
    attribute RequestCallback onerror;
    attribute RequestCallback onload;
    attribute RequestCallback onloadend;
    attribute RequestCallback onloadstart;
    attribute RequestCallback onprogress;
    attribute RequestCallback ontimeout;
    undefined open(string method, string url, optional boolean async, optional string user, optional string password);
    undefined setRequestHeader(string name, string value);
    [CallWith=ScriptState] undefined send(optional string body);
    undefined abort();
    string getResponseHeader(string name);
    string getAllResponseHeaders();
};
