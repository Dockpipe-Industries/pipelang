import { defineConfig, type CodeRabbitConfig } from "@coderabbitai/config";

export default defineConfig((context): CodeRabbitConfig => {
    const targetsDev = context.pr?.baseBranch === "dev";

    return {
        // Inherited labels can trigger a review even when auto-review is disabled.
        inheritance: targetsDev,
        reviews: {
            auto_review: {
                enabled: targetsDev,
                base_branches: ["^dev$"],
            },
        },
    };
});
