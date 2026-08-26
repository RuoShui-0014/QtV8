// V8 环境下的请求性能测试工具
class RequestPerformanceTester {
    constructor() {
        this.metrics = {
            startTime: 0,
            endTime: 0,
            firstByteTime: 0,
            totalBytes: 0,
            loadedBytes: 0,
            progressEvents: [],
            ttfb: 0,
            totalTime: 0,
            speed: 0
        };
    }

    // 获取当前时间戳（毫秒）
    getCurrentTime() {
        // 使用 V8 的 Date 对象
        return Date.now();
    }

    // 获取高精度时间（如果支持）
    getHighResTime() {
        // 尝试使用 V8 的 process.hrtime（如果可用）
        if (typeof process !== 'undefined' && process.hrtime) {
            const [seconds, nanoseconds] = process.hrtime();
            return seconds * 1000 + nanoseconds / 1000000; // 转换为毫秒
        }
        return this.getCurrentTime();
    }

    // 格式化字节数
    formatBytes(bytes) {
        if (bytes === 0) return '0 B';
        const k = 1024;
        const sizes = ['B', 'KB', 'MB', 'GB'];
        const i = Math.floor(Math.log(bytes) / Math.log(k));
        return parseFloat((bytes / Math.pow(k, i)).toFixed(2)) + ' ' + sizes[i];
    }

    // 格式化时间
    formatTime(ms) {
        if (ms < 1000) return ms.toFixed(2) + ' ms';
        return (ms / 1000).toFixed(2) + ' s';
    }

    // 执行请求测试
    testRequest(url, method = 'GET', body = null) {
        const req = new Request();
        const self = this;

        // 重置指标
        this.resetMetrics();

        console.log('='.repeat(60));
        console.log(`开始测试请求: ${method} ${url}`);
        console.log('='.repeat(60));

        // 记录开始时间
        this.metrics.startTime = this.getHighResTime();

        // 请求开始事件
        req.onloadstart = () => {
            const currentTime = self.getHighResTime();
            self.metrics.connectionTime = currentTime - self.metrics.startTime;
            console.log('\n[事件] 请求开始');
            console.log(`  - 连接建立时间: ${self.formatTime(self.metrics.connectionTime)}`);
        };

        // 请求进度事件
        req.onprogress = (str, size) => {
            const currentTime = self.getHighResTime();

            // 记录首字节时间
            if (self.metrics.firstByteTime === 0 && size > 0) {
                self.metrics.firstByteTime = currentTime;
                self.metrics.ttfb = currentTime - self.metrics.startTime;
                console.log(`\n[事件] 收到首个数据块`);
                console.log(`  - TTFB (Time To First Byte): ${self.formatTime(self.metrics.ttfb)}`);
            }

            // 更新统计数据
            self.metrics.loadedBytes += size;
            self.metrics.progressEvents.push({
                time: currentTime,
                bytes: size,
                totalLoaded: self.metrics.loadedBytes,
                timeSinceStart: currentTime - self.metrics.startTime
            });

            console.log(`[事件] 收到数据块: ${self.formatBytes(size)} (累计: ${self.formatBytes(self.metrics.loadedBytes)})`);
        };

        // 请求完成事件
        req.onload = (resp) => {
            const currentTime = self.getHighResTime();
            self.metrics.endTime = currentTime;
            self.metrics.totalBytes = self.metrics.loadedBytes;
            self.metrics.totalTime = currentTime - self.metrics.startTime;

            // 计算平均速度
            if (self.metrics.totalTime > 0) {
                self.metrics.speed = self.metrics.totalBytes / (self.metrics.totalTime / 1000);
            }

            console.log('\n[事件] 请求完成');
            console.log(`  - 响应状态: ${resp ? '成功' : '空响应'}`);
            console.log(`  - 总数据量: ${self.formatBytes(self.metrics.totalBytes)}`);
        };

        // 请求错误事件
        req.onerror = (error) => {
            const currentTime = self.getHighResTime();
            self.metrics.error = error;
            self.metrics.endTime = currentTime;
            self.metrics.totalTime = currentTime - self.metrics.startTime;

            console.error('\n[事件] 请求出错');
            console.error(`  - 错误信息: ${error}`);
            console.error(`  - 错误发生时间: ${self.formatTime(self.metrics.totalTime)}`);
        };

        // 请求结束事件（无论成功或失败）
        req.onloadend = () => {
            const currentTime = self.getHighResTime();
            if (self.metrics.endTime === 0) {
                self.metrics.endTime = currentTime;
                self.metrics.totalTime = currentTime - self.metrics.startTime;
            }

            console.log('\n[事件] 请求结束');
            console.log('\n' + '='.repeat(60));
            console.log('性能测试报告');
            console.log('='.repeat(60));

            // 打印详细性能数据
            self.printReport();
        };

        // 发送请求
        console.log(`\n正在发送 ${method} 请求到 ${url}...`);
        req.open(method, url);

        if (body && (method === 'POST' || method === 'PUT')) {
            req.send(body);
        } else {
            req.send();
        }
    }

    // 重置指标
    resetMetrics() {
        this.metrics = {
            startTime: 0,
            endTime: 0,
            firstByteTime: 0,
            totalBytes: 0,
            loadedBytes: 0,
            progressEvents: [],
            ttfb: 0,
            totalTime: 0,
            speed: 0,
            connectionTime: 0,
            error: null
        };
    }

    // 打印性能报告
    printReport() {
        const m = this.metrics;

        console.log(`\n⏱️  时间指标:`);
        console.log(`  - 总耗时: ${this.formatTime(m.totalTime)}`);
        console.log(`  - 连接建立时间: ${this.formatTime(m.connectionTime || 0)}`);
        console.log(`  - 首字节时间 (TTFB): ${this.formatTime(m.ttfb)}`);

        // 如果有错误，显示错误信息
        if (m.error) {
            console.log(`\n❌ 错误信息:`);
            console.log(`  - ${m.error}`);
        }

        console.log(`\n📊 数据指标:`);
        console.log(`  - 总数据量: ${this.formatBytes(m.totalBytes)}`);
        if (m.totalTime > 0 && m.totalBytes > 0) {
            console.log(`  - 平均下载速度: ${this.formatBytes(m.speed)}/s`);
        }
        console.log(`  - 进度事件数: ${m.progressEvents.length}`);

        // 计算进度事件的时间分布
        if (m.progressEvents.length > 1) {
            this.analyzeProgressEvents();
        }

        // 性能评分
        this.scorePerformance();

        console.log('\n' + '='.repeat(60));
    }

    // 分析进度事件
    analyzeProgressEvents() {
        const events = this.metrics.progressEvents;
        const timeGaps = [];

        for (let i = 1; i < events.length; i++) {
            const gap = events[i].time - events[i - 1].time;
            timeGaps.push(gap);
        }

        const avgGap = timeGaps.reduce((a, b) => a + b, 0) / timeGaps.length;
        const maxGap = Math.max(...timeGaps);
        const minGap = Math.min(...timeGaps);

        console.log(`\n📈 进度事件分析:`);
        console.log(`  - 平均数据块间隔: ${this.formatTime(avgGap)}`);
        console.log(`  - 最大数据块间隔: ${this.formatTime(maxGap)}`);
        console.log(`  - 最小数据块间隔: ${this.formatTime(minGap)}`);

        // 计算数据块大小分布
        const blockSizes = events.map(e => e.bytes);
        const avgBlockSize = blockSizes.reduce((a, b) => a + b, 0) / blockSizes.length;
        const maxBlockSize = Math.max(...blockSizes);
        const minBlockSize = Math.min(...blockSizes);

        console.log(`  - 平均数据块大小: ${this.formatBytes(avgBlockSize)}`);
        console.log(`  - 最大数据块大小: ${this.formatBytes(maxBlockSize)}`);
        console.log(`  - 最小数据块大小: ${this.formatBytes(minBlockSize)}`);

        // 计算每秒数据块数量
        if (this.metrics.totalTime > 0) {
            const eventsPerSecond = events.length / (this.metrics.totalTime / 1000);
            console.log(`  - 平均每秒数据块: ${eventsPerSecond.toFixed(2)} 个`);
        }
    }

    // 性能评分
    scorePerformance() {
        const m = this.metrics;
        let score = 100;
        const issues = [];

        // 如果有错误，直接给低分
        if (m.error) {
            score = 0;
            issues.push(`请求失败: ${m.error}`);
        } else {
            // TTFB 评分
            if (m.ttfb > 1000) {
                score -= 30;
                issues.push(`TTFB 过高 (${this.formatTime(m.ttfb)})`);
            } else if (m.ttfb > 500) {
                score -= 15;
                issues.push(`TTFB 较慢 (${this.formatTime(m.ttfb)})`);
            }

            // 总时间评分
            if (m.totalTime > 5000) {
                score -= 30;
                issues.push(`总耗时过长 (${this.formatTime(m.totalTime)})`);
            } else if (m.totalTime > 2000) {
                score -= 15;
                issues.push(`总耗时较慢 (${this.formatTime(m.totalTime)})`);
            }

            // 速度评分
            if (m.speed > 0) {
                if (m.speed < 100 * 1024) { // 小于 100 KB/s
                    score -= 30;
                    issues.push(`下载速度过慢 (${this.formatBytes(m.speed)}/s)`);
                } else if (m.speed < 500 * 1024) { // 小于 500 KB/s
                    score -= 15;
                    issues.push(`下载速度一般 (${this.formatBytes(m.speed)}/s)`);
                }
            }

            // 连接时间评分
            if (m.connectionTime > 1000) {
                score -= 15;
                issues.push(`连接建立时间过长 (${this.formatTime(m.connectionTime)})`);
            }
        }

        console.log(`\n🎯 性能评分: ${score}/100`);

        if (issues.length > 0) {
            console.log(`\n⚠️  性能问题:`);
            issues.forEach(issue => console.log(`  - ${issue}`));
        } else {
            console.log(`\n✅ 性能良好，无明显问题`);
        }

        if (score >= 80) {
            console.log(`\n💯 评级: 优秀`);
        } else if (score >= 60) {
            console.log(`\n👍 评级: 良好`);
        } else if (score >= 40) {
            console.log(`\n⚠️  评级: 一般`);
        } else {
            console.log(`\n❌ 评级: 较差`);
        }
    }

    // 批量测试多个请求（使用简单的 setTimeout）
    batchTest(urls, delay = 1000) {
        console.log(`开始批量测试 ${urls.length} 个请求`);
        console.log('='.repeat(60));

        let index = 0;

        const testNext = () => {
            if (index < urls.length) {
                console.log(`\n[批量测试 ${index + 1}/${urls.length}]`);
                this.testRequest(urls[index]);
                index++;

                if (index < urls.length) {
                    // 使用 V8 的 setTimeout
                    setTimeout(testNext, delay);
                }
            } else {
                console.log('\n批量测试完成');
            }
        };

        testNext();
    }
}

// 使用示例
const tester = new RequestPerformanceTester();

// 单个请求测试
tester.testRequest('https://www.baidu.com/');

// POST 请求测试
// tester.testRequest('https://example.com/api', 'POST', '{"key": "value"}');

// 批量测试
// const urls = [
//     'https://www.baidu.com/',
//     'https://www.example.com/',
//     'https://www.test.com/'
// ];
// tester.batchTest(urls, 2000); // 间隔2秒