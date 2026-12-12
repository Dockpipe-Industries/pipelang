# Operator review draft. Neither bucket has a public endpoint until DNS,
# retention and access policy have been reviewed.
terraform {
  required_providers {
    cloudflare = {
      source  = "cloudflare/cloudflare"
      version = "~> 5.0"
    }
  }
}

variable "account_id" {
  type = string
}

variable "staging_bucket" {
  type = string
}

variable "release_bucket" {
  type = string
}

resource "cloudflare_r2_bucket" "staging" {
  account_id = var.account_id
  name       = var.staging_bucket

  lifecycle {
    prevent_destroy = true
    precondition {
      condition     = var.staging_bucket != var.release_bucket
      error_message = "Use distinct staging and release buckets."
    }
  }
}

resource "cloudflare_r2_bucket" "release" {
  account_id = var.account_id
  name       = var.release_bucket

  lifecycle {
    prevent_destroy = true
  }
}

variable "approved_public_origin" {
  type = object({
    zone_id  = string
    hostname = string
  })
  default = null
}

resource "cloudflare_r2_custom_domain" "release" {
  count       = var.approved_public_origin == null ? 0 : 1
  account_id  = var.account_id
  bucket_name = cloudflare_r2_bucket.release.name
  zone_id     = var.approved_public_origin.zone_id
  domain      = var.approved_public_origin.hostname
  enabled     = true
}
