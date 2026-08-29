dictionary HttpResponse {
    long status_code;
    string body;
    string status_text;
    boolean success;
    string error_message;
    string effective_url;
};

[Exposed=Dao]
interface Request {
    [CallWith=ScriptState] constructor();
    attribute RequestCallback onabort;
    attribute RequestCallback onerror;
    attribute RequestCallback onload;
    attribute RequestCallback onloadend;
    attribute RequestCallback onloadstart;
    attribute RequestCallback onprogress;
    attribute RequestCallback ontimeout;
    void open(string method, string url, optional boolean async, optional string user, optional string password);
    [CallWith=ScriptState] void send(optional string body);
    void abort();
};
